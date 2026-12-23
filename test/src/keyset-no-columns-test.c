/*
 * Test scrolling a keyset-driven cursor on a result without data columns.
 *
 * The driver expands "*" from the column information it caches for the
 * connection, so the statement stays updatable after another session has
 * dropped all columns of the table. The server then returns only the key
 * columns that the driver appended. A row of such a result is 0 bytes
 * long in the row cache. A fetch that asks for more rows than the
 * previous fetch enlarges the row cache with realloc(). realloc() to
 * size 0 may return NULL, and the driver must not read that NULL as an
 * allocation failure.
 *
 * The table has an inheritance child, so that its rows are keyed on
 * (ctid, tableoid) and reloaded by SC_pos_reload_needed().
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * The cached column information is dropped when the connection itself
 * runs DDL, so another connection drops the columns.
 */
static void
exec_sql_in_other_session(const char *sql)
{
	SQLRETURN	rc;
	SQLHDBC		other_conn = SQL_NULL_HDBC;
	HSTMT		other_hstmt = SQL_NULL_HSTMT;
	char		connstr[256];

	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &other_conn);
	CHECK_CONN_RESULT(rc, "failed to allocate conn handle", other_conn);
	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	rc = SQLDriverConnect(other_conn, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", other_conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, other_conn, &other_hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", other_conn);
	exec_sql(other_hstmt, sql);
	SQLFreeHandle(SQL_HANDLE_STMT, other_hstmt);
	SQLDisconnect(other_conn);
	SQLFreeHandle(SQL_HANDLE_DBC, other_conn);
}

static void
fetch_scroll(HSTMT hstmt, const char *label, SQLSMALLINT orientation)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, orientation, 0);
	if (SQL_SUCCEEDED(rc))
		printf("fetch %s: ok\n", label);
	else if (SQL_NO_DATA == rc)
		printf("fetch %s: no data\n", label);
	else
	{
		printf("fetch %s: failed\n", label);
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
	fflush(stdout);
}

/*
 * The last row needs a row cache of one row, the first rowset after it a
 * larger one.
 */
static void
scroll_keyset_cursor(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	ncols = 0;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT * FROM keyset_nocol_parent",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLNumResultCols(hstmt, &ncols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);
	printf("result columns: %d\n", ncols);
	fetch_scroll(hstmt, "last", SQL_FETCH_LAST);
	fetch_scroll(hstmt, "first", SQL_FETCH_FIRST);
	fetch_scroll(hstmt, "next", SQL_FETCH_NEXT);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	/* the default; with UseDeclareFetch=1 a fetch does not re-read by key */
	test_connect_ext("UseDeclareFetch=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_sql(hstmt, "DROP TABLE IF EXISTS "
			 "keyset_nocol_child, keyset_nocol_parent");
	exec_sql(hstmt, "CREATE TABLE keyset_nocol_parent (id int, t text)");
	exec_sql(hstmt, "CREATE TABLE keyset_nocol_child () "
			 "INHERITS (keyset_nocol_parent)");
	exec_sql(hstmt, "INSERT INTO keyset_nocol_parent "
			 "VALUES (1, 'p1'), (2, 'p2'), (3, 'p3')");

	printf("Scrolling a keyset-driven cursor on the table\n");
	scroll_keyset_cursor();

	printf("\nAnother session drops all columns of the table\n");
	exec_sql_in_other_session("ALTER TABLE keyset_nocol_parent "
							  "DROP COLUMN id, DROP COLUMN t");

	printf("\nScrolling a keyset-driven cursor on the table again\n");
	scroll_keyset_cursor();

	exec_sql(hstmt, "DROP TABLE keyset_nocol_child, keyset_nocol_parent");
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
