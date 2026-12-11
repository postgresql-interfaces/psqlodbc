/*
 * A failed SQLBulkOperations() must leave the connection in autocommit
 * mode: a row inserted after the failed call is committed like one
 * inserted before it.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	printf("OK: %s\n", sql);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	SQLLEN		id_ind;
	SQLUINTEGER	autocommit;

	test_connect();
	exec_sql("DROP TABLE IF EXISTS bulk_error_autocommit_tab");
	exec_sql("CREATE TABLE bulk_error_autocommit_tab (id int4 PRIMARY KEY)");
	exec_sql("INSERT INTO bulk_error_autocommit_tab VALUES (1)");

	/* updatable cursor with bookmarks on, but column 0 is never bound */
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr(SQL_ATTR_CURSOR_TYPE) failed",
					  hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr(SQL_ATTR_CONCURRENCY) failed",
					  hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr(SQL_ATTR_USE_BOOKMARKS) failed",
					  hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM bulk_error_autocommit_tab", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	rc = SQLBulkOperations(hstmt, SQL_UPDATE_BY_BOOKMARK);
	printf("SQLBulkOperations(SQL_UPDATE_BY_BOOKMARK) returned %d\n", rc);
	print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	rc = SQLGetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT, &autocommit,
						   sizeof(autocommit), NULL);
	CHECK_CONN_RESULT(rc, "SQLGetConnectAttr(SQL_ATTR_AUTOCOMMIT) failed",
					  conn);
	printf("SQL_ATTR_AUTOCOMMIT is %s\n",
		   autocommit == SQL_AUTOCOMMIT_ON ? "on" : "off");
	exec_sql("INSERT INTO bulk_error_autocommit_tab VALUES (2)");
	test_disconnect();

	/* a new session sees only what was committed */
	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM bulk_error_autocommit_tab ORDER BY id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	exec_sql("DROP TABLE bulk_error_autocommit_tab");
	test_disconnect();

	return 0;
}
