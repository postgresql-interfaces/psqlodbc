/*
 * Test that the driver's query parser takes an array constructor in the
 * select list for one field, whatever commas are between its brackets.
 *
 * The parser pairs its fields with the result columns by position. A
 * split of ARRAY[a, b] at the comma gives one field more than the server
 * returns columns, and pairs every later column with its neighbour:
 * SQLSetPos(SQL_UPDATE) on an updatable cursor stores the bound value in
 * the column before the bound one, and with Parse=1 SQLDescribeCol
 * describes the column before, so that a buffer sized from the description
 * is too small for what SQLFetch returns (here a 16-byte uuid for a
 * smallint).
 *
 * A column alias list, as in t x(k, c), pairs the names of the select list
 * with other columns of the table than the ones of those names, so such a
 * cursor is read-only, and Parse=1 describes it from the server's result.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/*
 * Update the last column of the cursor's only row, with that column alone
 * bound, as an application does which lets its user edit one field.
 */
static void
update_last_column(HSTMT hstmt, const char *sql, const char *newval)
{
	SQLRETURN	rc;
	SQLSMALLINT	ncols;
	char		buf[64];
	SQLLEN		ind;

	printf("%s\n", sql);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLNumResultCols(hstmt, &ncols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);
	rc = SQLBindCol(hstmt, ncols, SQL_C_CHAR, buf, sizeof(buf), &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	printf("column %d: %s -> %s\n", ncols, buf, newval);

	snprintf(buf, sizeof(buf), "%s", newval);
	ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (!SQL_SUCCEEDED(rc))
		print_diag("SQLSetPos failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
describe(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	printf("%s\n", sql);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	print_result_meta(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	/*** Positioned updates, with the parser used as updatable cursors do ***/
	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE parse_array_tab "
		"(id int4 primary key, a text, b text, c text, d text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO parse_array_tab VALUES (1, 'a', 'b', 'c', 'd')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);

	update_last_column(hstmt,
		"SELECT ARRAY[a, b] AS ab, c, d FROM parse_array_tab", "d1");
	/* the more commas, the further the columns were shifted */
	update_last_column(hstmt,
		"SELECT ARRAY[a, b, c] AS abc, id, a, b FROM parse_array_tab", "b1");
	update_last_column(hstmt,
		"SELECT ARRAY[ARRAY[a, b], ARRAY[c, d]], (ARRAY[b, c])[1], a"
		" FROM parse_array_tab", "a1");
	/* a subscript, and a parenthesis inside the brackets */
	update_last_column(hstmt,
		"SELECT (ARRAY[a, b])[2], ARRAY[coalesce(a, b), d], c"
		" FROM parse_array_tab", "c1");
	/* x.b is the column a of the table */
	update_last_column(hstmt,
		"SELECT id, b FROM parse_array_tab x(id, b, a, c, d)", "b2");

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_READ_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_FORWARD_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);

	printf("Querying the table again\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, a, b, c, d FROM parse_array_tab", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	/*** Descriptions from the parser ***/
	test_connect_ext("Parse=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE parse_array_desc "
		"(a text, b text, n smallint, u uuid)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	describe(hstmt, "SELECT ARRAY[a, b] AS ab, n, u FROM parse_array_desc");
	describe(hstmt, "SELECT n, ARRAY[a, b, a], u FROM parse_array_desc");
	describe(hstmt, "SELECT (ARRAY[a, b])[1] AS a1, n, u"
					" FROM parse_array_desc");
	/* x.n is the column a of the table, x.u the column n */
	describe(hstmt, "SELECT n, u FROM parse_array_desc x(n, b, u, a)");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	/* Clean up */
	test_disconnect();

	return 0;
}
