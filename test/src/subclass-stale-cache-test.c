/*
 * Test a positioned delete on a table that got an inheritance child
 * after this connection cached its columns.
 *
 * The connection's cache of table information says whether the table has
 * children. Without children a positioned write finds its row by ctid
 * alone, and in a table with children that ctid also matches a row of a
 * child. CREATE TABLE does not empty the cache, so the entry made before
 * the child existed must not be used for the next cursor on the table.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_cmd(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/*
 * Open an updatable cursor on the table and fetch the first row. With
 * do_delete, delete that row with SQLSetPos(SQL_DELETE).
 */
static void
open_cursor(const char *label, BOOL do_delete)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	SQLLEN		id_len;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, t FROM subclass_stale_parent ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_len);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("%s: fetched id %d\n", label, (int) id);

	if (do_delete)
	{
		rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos(SQL_DELETE) failed", hstmt);
		printf("%s: SQLSetPos(SQL_DELETE) succeeded\n", label);
	}
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	exec_cmd(hstmt, "DROP TABLE IF EXISTS subclass_stale_parent CASCADE");
	exec_cmd(hstmt, "CREATE TABLE subclass_stale_parent (id int, t text)");
	exec_cmd(hstmt, "INSERT INTO subclass_stale_parent VALUES (1, 'parent')");

	/* fills the connection's cache, without children */
	open_cursor("without child", FALSE);

	/* the first row of the child has the ctid of the parent's row */
	exec_cmd(hstmt, "CREATE TABLE subclass_stale_child () "
			 "INHERITS (subclass_stale_parent)");
	exec_cmd(hstmt, "INSERT INTO subclass_stale_child VALUES (2, 'child')");

	/* deletes the parent's row and leaves the child's */
	open_cursor("with child", TRUE);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, t FROM subclass_stale_parent ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	exec_cmd(hstmt, "DROP TABLE subclass_stale_parent CASCADE");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	test_disconnect();

	return 0;
}
