/*
 * Test SQLFetch() on a row in which one bound column cannot be converted
 * and a later bound column is truncated.
 *
 * The fetch must fail with the error of the first column. The truncation
 * of the later column is only a warning. If the driver reported the
 * warning in place of the error, SQLFetch() would return
 * SQL_SUCCESS_WITH_INFO for a row whose first buffer was not filled. That
 * buffer holds what the application left in it, such as the value of the
 * previous row.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static const char *
rc_name(SQLRETURN rc)
{
	switch (rc)
	{
		case SQL_SUCCESS:
			return "SQL_SUCCESS";
		case SQL_SUCCESS_WITH_INFO:
			return "SQL_SUCCESS_WITH_INFO";
		case SQL_ERROR:
			return "SQL_ERROR";
		case SQL_NO_DATA:
			return "SQL_NO_DATA";
	}
	return "unexpected return code";
}

/*
 * Fetch the rows of a query into a 32-bit integer and an 8-byte string,
 * up to the first row that fails. The integer has a length/indicator
 * buffer only if account_has_indicator is set.
 */
static void
fetch_rows(HSTMT hstmt, const char *query, BOOL account_has_indicator)
{
	SQLRETURN	rc;
	SQLINTEGER	account = 0;
	char		memo[8] = "";
	SQLLEN		account_ind = 0, memo_ind = 0;

	printf("%s\n", query);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &account, 0,
					account_has_indicator ? &account_ind : NULL);
	CHECK_STMT_RESULT(rc, "SQLBindCol account failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, memo, sizeof(memo), &memo_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol memo failed", hstmt);

	while (SQL_NO_DATA != (rc = SQLFetch(hstmt)))
	{
		printf("SQLFetch returned %s\n", rc_name(rc));
		if (SQL_SUCCESS != rc)
			print_diag(NULL, SQL_HANDLE_STMT, hstmt);
		if (!SQL_SUCCEEDED(rc))
			break;
		printf("account %d, memo \"%s\"\n", (int) account, memo);
	}
	printf("\n");

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt CLOSE failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt UNBIND failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* A truncation alone is a warning, and the row is returned */
	fetch_rows(hstmt,
			   "SELECT * FROM (VALUES (1001::bigint, 'alice'),"
			   " (1002, 'a long memo')) AS t(account, memo) ORDER BY account",
			   TRUE);

	/* The account of the second row does not fit in SQL_C_SLONG */
	fetch_rows(hstmt,
			   "SELECT * FROM (VALUES (1001::bigint, 'alice'),"
			   " (9999999999, 'mallory')) AS t(account, memo) ORDER BY account",
			   TRUE);

	/* The same, and its memo does not fit in the buffer either */
	fetch_rows(hstmt,
			   "SELECT * FROM (VALUES (1001::bigint, 'alice'),"
			   " (9999999999, 'a long memo')) AS t(account, memo)"
			   " ORDER BY account",
			   TRUE);

	/* A NULL account, without an indicator buffer to report it in */
	fetch_rows(hstmt,
			   "SELECT * FROM (VALUES (1001::bigint, 'alice'),"
			   " (NULL, 'mallory')) AS t(account, memo) ORDER BY account",
			   FALSE);

	/* The same, and its memo does not fit in the buffer */
	fetch_rows(hstmt,
			   "SELECT * FROM (VALUES (1001::bigint, 'alice'),"
			   " (NULL, 'a long memo')) AS t(account, memo) ORDER BY account",
			   FALSE);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
