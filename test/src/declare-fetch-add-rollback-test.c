/*
 * Test adding rows through an updatable cursor read with UseDeclareFetch=1
 * when the add is rolled back.
 *
 * In autocommit mode the driver commits each added row. A deferred unique
 * constraint makes that commit fail, and the row is rolled back. It must
 * then disappear from the result set, from the list of added rows as well
 * as from the row cache. If it stays in the cache, the row added next gets
 * its key stored next to the values of the rolled back row, and a
 * positioned update or delete of the row the application sees hits the
 * other one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static HSTMT		hstmt = SQL_NULL_HSTMT;
static SQLINTEGER	id;
static SQLCHAR		name[64];
static SQLLEN		id_ind, name_ind;

static void
add_row(const char *value)
{
	SQLRETURN	rc;

	id_ind = SQL_IGNORE;		/* serial column */
	snprintf((char *) name, sizeof(name), "%s", value);
	name_ind = SQL_NTS;
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	printf("add '%s': %s\n", value, SQL_SUCCEEDED(rc) ? "ok" : "rejected");
}

static void
show_row(int rowno)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, rowno);
	if (rc == SQL_NO_DATA)
		printf("row %d: no data\n", rowno);
	else
	{
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		printf("row %d: %s\n", rowno, (char *) name);
	}
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt_cmd = SQL_NULL_HSTMT;

	test_connect_ext("UseDeclareFetch=1;Fetch=100");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cmd);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"CREATE TEMPORARY TABLE addrb_items (id serial PRIMARY KEY, "
		"name text UNIQUE DEFERRABLE INITIALLY DEFERRED)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt_cmd);
	/* 122 rows, more than one block of 100 rows */
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"INSERT INTO addrb_items (name)"
		" SELECT 'item ' || g FROM generate_series(1, 122) g", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt_cmd);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM addrb_items ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	/* the second block of rows reaches the end of the result */
	show_row(110);

	/* 'item 5' exists, so the commit of this add fails */
	add_row("item 5");
	add_row("first added");
	add_row("second added");

	show_row(123);
	show_row(124);
	show_row(125);

	/* delete the row the cursor is shown to be on */
	show_row(123);
	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos SQL_DELETE failed", hstmt);
	printf("deleted '%s'\n", (char *) name);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("added rows left in the table:\n");
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"SELECT name FROM addrb_items WHERE id > 122 ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt_cmd);
	print_result(hstmt_cmd);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cmd);
	test_disconnect();

	return 0;
}
