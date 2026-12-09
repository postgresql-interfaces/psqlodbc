/*
 * Test that adding a row through an updatable cursor marks the added row
 * and no other one.
 *
 * The key of the added row is appended to the keyset only when its place
 * is in the cache. With UseDeclareFetch=1 the added rows are not counted
 * among the rows of the result until the end of the cursor is known, and
 * an INSERT that a trigger has skipped adds no row at all. In both cases
 * the last row of the result is not the added one, and its status must be
 * left alone: a row deleted there would be fetched again with the key of
 * its dead version, and a row of the current rowset would no longer be
 * taken for one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define	BLOCK	10
#define	NROWS	15

static HSTMT		hstmt = SQL_NULL_HSTMT;
static SQLINTEGER	id;
static SQLCHAR		name[64];
static SQLLEN		id_ind, name_ind;

static void
exec_cmd(char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt_cmd = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cmd);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt_cmd);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cmd);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_cmd);
}

static void
connect_and_setup(char *option)
{
	SQLRETURN	rc;

	test_connect_ext(option);

	exec_cmd("CREATE TEMPORARY TABLE addstatus_items"
			 " (id int PRIMARY KEY, name text)");
	/* NROWS rows */
	exec_cmd("INSERT INTO addstatus_items"
			 " SELECT g, 'item ' || g FROM generate_series(1, 15) g");
	/* the trigger skips a row with a negative id, without an error */
	exec_cmd("CREATE FUNCTION pg_temp.addstatus_skip() RETURNS trigger"
			 " LANGUAGE plpgsql AS 'BEGIN RETURN NULL; END'");
	exec_cmd("CREATE TRIGGER addstatus_skip BEFORE INSERT ON addstatus_items"
			 " FOR EACH ROW WHEN (NEW.id < 0)"
			 " EXECUTE PROCEDURE pg_temp.addstatus_skip()");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
}

static void
open_cursor(int row)
{
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM addstatus_items ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, row);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("positioned on id=%d\n", (int) id);
}

static void
delete_row(void)
{
	SQLRETURN	rc;

	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos SQL_DELETE failed", hstmt);
	printf("deleted id=%d\n", (int) id);
}

static void
add_row(int new_id)
{
	SQLRETURN	rc;

	id = new_id;
	id_ind = 0;
	snprintf((char *) name, sizeof(name), "added %d", new_id);
	name_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
	if (new_id < 0)
	{
		/* the return code of an INSERT that adds no row is not checked */
		printf("tried to add id=%d\n", new_id);
		return;
	}
	CHECK_STMT_RESULT(rc, "SQLSetPos SQL_ADD failed", hstmt);
	printf("added id=%d\n", new_id);
}

static void
fetch_row(SQLSMALLINT orientation, char *which)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, orientation, 0);
	if (SQL_NO_DATA == rc)
	{
		printf("no %s row\n", which);
		return;
	}
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("%s row is id=%d\n", which, (int) id);
}

static void
close_cursor(void)
{
	SQLRETURN	rc;

	fflush(stdout);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	char		option[64];

	/*
	 * The rows are read in blocks through a cursor. On the last row of the
	 * first block the end of the cursor is not known.
	 */
	snprintf(option, sizeof(option), "UseDeclareFetch=1;Fetch=%d", BLOCK);
	connect_and_setup(option);

	printf("-- delete the last row read, add a row,"
		   " fetch the row after the deleted one\n");
	open_cursor(BLOCK);
	delete_row();
	add_row(101);
	fetch_row(SQL_FETCH_PRIOR, "prior");
	fetch_row(SQL_FETCH_NEXT, "next");
	close_cursor();

	printf("-- add a row, update the row the cursor is on\n");
	open_cursor(BLOCK);
	add_row(102);
	id = BLOCK;
	id_ind = 0;
	strcpy((char *) name, "updated");
	name_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("row updated\n");
	else
		print_diag("updating the row", SQL_HANDLE_STMT, hstmt);
	close_cursor();

	test_disconnect();

	/*
	 * The whole result is read at once. The last row is deleted and the
	 * INSERT adds no row.
	 */
	connect_and_setup("UseDeclareFetch=0");

	printf("-- delete the last row, add a row the table doesn't take,"
		   " fetch the deleted row\n");
	open_cursor(NROWS);
	delete_row();
	add_row(-1);
	fetch_row(SQL_FETCH_PRIOR, "prior");
	fetch_row(SQL_FETCH_NEXT, "next");
	close_cursor();

	test_disconnect();

	return 0;
}
