/*
 * Test scrolling to the end of a server-side cursor (UseDeclareFetch=1)
 * when the MOVE ALL that the driver sends to find the last row fails.
 *
 * The cursor's query divides by zero at a row after the blocks that
 * were fetched, so the rows read so far are fine and the MOVE ALL is
 * answered with an error. SQLFetchScroll must report that error, not
 * return the last of the rows read so far as the last row of the result.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define	NROWS	300
#define	FAILING_ROW	"1000 / (id - 280) < 1000"

static void
scroll_from_end(const char *label, const char *condition,
				SQLSMALLINT orientation, SQLLEN offset)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[200];
	SQLINTEGER	id;
	SQLLEN		cbLen;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &cbLen);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	snprintf(sql, sizeof(sql),
			 "select id, note from moveall_tbl where %s", condition);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/* past the first block of 100 rows, so a second block is read */
	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 150);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll ABSOLUTE failed", hstmt);
	printf("%s: row 150 is %d\n", label, (int) id);

	rc = SQLFetchScroll(hstmt, orientation, offset);
	if (SQL_SUCCEEDED(rc))
		printf("%s: last row is %d\n", label, (int) id);
	else
	{
		printf("%s: scrolling to the last row failed\n", label);
		print_diag("", SQL_HANDLE_STMT, hstmt);
	}

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[300];

	/*
	 * Fetch=100 and Protocol=7.4-2 are the defaults. The test sets them
	 * here because "make installcheck-all" also runs every test with
	 * Protocol=7.4-1 and Protocol=7.4-0 in the data source. With 7.4-0 the
	 * failed MOVE leaves the transaction aborted and the statements after
	 * it fail.
	 */
	test_connect_ext("UseDeclareFetch=1;Fetch=100;Protocol=7.4-2");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	snprintf(sql, sizeof(sql),
			 "create temporary table moveall_tbl as "
			 "select g as id, 'item ' || g as note "
			 "from generate_series(1, %d) g",
			 NROWS);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "create table failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	scroll_from_end("all rows, last", "id > 0", SQL_FETCH_LAST, 0);
	scroll_from_end("all rows, absolute -1", "id > 0", SQL_FETCH_ABSOLUTE, -1);
	/* reading row 280 fails with a division by zero */
	scroll_from_end("failing row, last", FAILING_ROW, SQL_FETCH_LAST, 0);
	scroll_from_end("failing row, absolute -1", FAILING_ROW,
					SQL_FETCH_ABSOLUTE, -1);

	test_disconnect();

	return 0;
}
