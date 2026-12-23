/*
 * Test that rolling back to a savepoint undoes, in a declare/fetch cursor,
 * only what was done to a row since the savepoint.
 *
 * The driver keeps the rows updated through an updatable cursor, with
 * their new keys. When it fetches those rows again, it returns the kept
 * rows in place of the fetched ones. A row updated before the savepoint
 * must be returned from the kept rows after the rollback as well.
 * Otherwise the row is shown with contents and a ctid that the rollback
 * has undone. The next positioned operation then does not find the row,
 * or changes another row.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static HSTMT		hstmt_cursor;
static SQLINTEGER	id;
static SQLCHAR		name[64];
static SQLLEN		id_ind, name_ind;

static void
exec_cmd(char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	if (0 == strncmp(sql, "SELECT", 6))
		print_result(hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
go_to(SQLLEN position)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt_cursor, SQL_FETCH_ABSOLUTE, position);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt_cursor);
}

/* scroll to row 12 and back, so that the driver fetches the row again */
static void
show_row(SQLLEN position)
{
	go_to(12);
	go_to(position);
	printf("row %d: id=%d name=%s\n", (int) position, (int) id, name);
}

static void
update_row(SQLLEN position, const char *value)
{
	SQLRETURN	rc;

	go_to(position);
	strcpy((char *) name, value);
	name_ind = SQL_NTS;
	rc = SQLSetPos(hstmt_cursor, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQL_UPDATE failed", hstmt_cursor);
	if (SQL_SUCCESS != rc)
		print_diag("SQL_UPDATE", SQL_HANDLE_STMT, hstmt_cursor);
}

static void
delete_row(SQLLEN position)
{
	SQLRETURN	rc;

	go_to(position);
	rc = SQLSetPos(hstmt_cursor, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQL_DELETE failed", hstmt_cursor);
}

static void
run_test(char *extraparams)
{
	SQLRETURN	rc;

	printf("** %s **\n", extraparams);
	test_connect_ext(extraparams);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "failed to turn autocommit off", conn);

	exec_cmd("CREATE TEMPORARY TABLE rbkept (id int PRIMARY KEY, name text)");
	exec_cmd("INSERT INTO rbkept "
			 "SELECT g, 'name ' || g FROM generate_series(1, 12) g");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt_cursor);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt_cursor);
	rc = SQLExecDirect(hstmt_cursor, (SQLCHAR *)
		"SELECT id, name FROM rbkept ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt_cursor);
	rc = SQLBindCol(hstmt_cursor, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt_cursor);
	rc = SQLBindCol(hstmt_cursor, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt_cursor);

	/* updates before the savepoint, updates and a delete after it */
	update_row(2, "kept 2a");
	update_row(3, "kept 3");
	update_row(2, "kept 2b");
	exec_cmd("SAVEPOINT before_undone");
	update_row(2, "undone 2a");
	update_row(2, "undone 2b");
	delete_row(3);
	update_row(4, "undone 4");
	exec_cmd("ROLLBACK TO before_undone");

	show_row(2);
	show_row(3);
	show_row(4);

	/* a positioned update finds each row by the key that the cursor has */
	update_row(2, "final 2");
	update_row(3, "final 3");
	update_row(4, "final 4");
	show_row(2);
	show_row(3);
	show_row(4);
	exec_cmd("SELECT id, name FROM rbkept WHERE id < 6 ORDER BY id");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cursor);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_cursor);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	test_disconnect();
}

int main(int argc, char **argv)
{
	run_test("UseDeclareFetch=1;Fetch=4");
	run_test("UseDeclareFetch=0");

	return 0;
}
