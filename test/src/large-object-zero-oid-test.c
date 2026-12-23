/*
 * Test reading a large object column whose value is OID 0.
 *
 * OID 0 is not the OID of a large object. The driver returns it as NULL
 * and does not store a value in the application's buffer. Like any other
 * NULL, it needs an indicator: without one the fetch must fail with 22002
 * instead of reporting success and leaving the buffer as it was.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
print_outcome(const char *what, SQLRETURN rc, HSTMT hstmt, const char *buf,
			  SQLLEN *ind)
{
	if (!SQL_SUCCEEDED(rc))
	{
		printf("%s: failed, buffer '%s'\n", what, buf);
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
	else if (ind && *ind == SQL_NULL_DATA)
		printf("%s: NULL, buffer '%s'\n", what, buf);
	else
		printf("%s: succeeded without NULL indicator, buffer '%s'\n",
			   what, buf);
}

int main(int argc, char **argv)
{
	int			rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLHDESC	ard;
	char		buf[100];
	SQLLEN		ind;
	SQLLEN		len;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	/* A bound column with an indicator gets SQL_NULL_DATA */
	strcpy(buf, "untouched");
	ind = 0;
	rc = SQLBindCol(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 0::lo", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	print_outcome("SQLFetch with indicator", rc, hstmt, buf, &ind);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Without an indicator the driver cannot report the NULL: 22002 */
	strcpy(buf, "untouched");
	rc = SQLBindCol(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), NULL);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 0::lo", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	print_outcome("SQLFetch without indicator", rc, hstmt, buf, NULL);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * With separate length and indicator pointers, the NULL goes to the
	 * indicator. With only a length pointer the column does not have an
	 * indicator, and the fetch must fail with 22002.
	 */
	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_APP_ROW_DESC, &ard, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);

	strcpy(buf, "untouched");
	ind = len = 0;
	rc = SQLBindCol(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), &len);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLSetDescField(ard, 1, SQL_DESC_INDICATOR_PTR, &ind, 0);
	CHECK_STMT_RESULT(rc, "SQLSetDescField failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 0::lo", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	print_outcome("SQLFetch with separate indicator", rc, hstmt, buf, &ind);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	strcpy(buf, "untouched");
	len = 0;
	rc = SQLSetDescField(ard, 1, SQL_DESC_INDICATOR_PTR, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLSetDescField failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 0::lo", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	print_outcome("SQLFetch with length pointer only", rc, hstmt, buf, NULL);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* SQLGetData with an indicator, and then without one */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 0::lo", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	strcpy(buf, "untouched");
	ind = 0;
	rc = SQLGetData(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), &ind);
	print_outcome("SQLGetData with indicator", rc, hstmt, buf, &ind);
	strcpy(buf, "untouched");
	rc = SQLGetData(hstmt, 1, SQL_C_BINARY, buf, sizeof(buf), NULL);
	print_outcome("SQLGetData without indicator", rc, hstmt, buf, NULL);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Clean up */
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
