/*
 * Test that the driver's query parser counts an empty string literal in a
 * select list as a result column.
 *
 * The parser pairs its fields with the result columns by position. If it
 * drops '', it has one field less than the result has columns, and every
 * later field stands for the column to its left. SQLSetPos(SQL_UPDATE) on
 * an updatable cursor then stores the value bound to one column in the
 * next one, and with Parse=1 SQLDescribeCol describes the wrong columns
 * before execution: an application that sizes its buffers from the
 * description gets a 16-byte uuid written into the 2-byte buffer of a
 * smallint. An empty dollar-quoted literal, $$$$, is a column too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define NCOLS	4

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
	char		buf[NCOLS][64];
	SQLLEN		ind[NCOLS];
	int			i;

	/*
	 * An updatable cursor parses the statement whatever the Parse option
	 * says.
	 */
	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE parse_empty_lit_upd "
		"(id int4 primary key, note text, status text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO parse_empty_lit_upd VALUES (1, 'new', 'pending')",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);

	printf("Updating note through a cursor with an empty literal column\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, '', note, status FROM parse_empty_lit_upd", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	for (i = 0; i < NCOLS; i++)
	{
		rc = SQLBindCol(hstmt, i + 1, SQL_C_CHAR, buf[i], sizeof(buf[0]),
						&ind[i]);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	}
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	printf("fetched: %s\t%s\t%s\t%s\n", buf[0], buf[1], buf[2], buf[3]);

	/* Only note, the third column, is to be written */
	for (i = 0; i < NCOLS; i++)
		ind[i] = SQL_IGNORE;
	strcpy(buf[2], "approved");
	ind[2] = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, note, status FROM parse_empty_lit_upd", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	/* With Parse=1 the parsed fields answer SQLDescribeCol before execution */
	test_connect_ext("Parse=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* The wider type comes first so that a shift would show */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE parse_empty_lit_desc "
		"(id int4, serial_no uuid, qty smallint)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	describe(hstmt, "SELECT id, '', serial_no, qty FROM parse_empty_lit_desc");
	describe(hstmt, "SELECT '', '', qty FROM parse_empty_lit_desc");
	describe(hstmt, "SELECT serial_no, qty, '' FROM parse_empty_lit_desc");
	describe(hstmt, "SELECT id, '' AS label, qty FROM parse_empty_lit_desc");
	/* a literal that is not empty, for comparison */
	describe(hstmt, "SELECT id, 'x', serial_no, qty FROM parse_empty_lit_desc");
	describe(hstmt, "SELECT id, $$$$, serial_no, qty"
					" FROM parse_empty_lit_desc");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	/* Clean up */
	test_disconnect();

	return 0;
}
