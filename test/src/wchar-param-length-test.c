/*
 * Test a SQL_C_WCHAR parameter that is too long for the driver to convert
 * to the client encoding.
 *
 * On a connection whose client encoding is not UTF8, the driver converts
 * a wide character parameter with the C library, and counts its
 * characters in an int on the way. A value of 4 GiB has 2^31 of them,
 * more than an int holds, so the driver must refuse it.
 *
 * Only a connection opened through the ANSI API uses a client encoding
 * other than UTF8. Here it is the one that ConnSettings asks for. The
 * value begins with a euro sign, which the C locale of this program
 * cannot represent. So a driver that converts the value with the C
 * library refuses it. This is true even for a driver that can count
 * 2^31 characters. The rest is zero and never written, so those pages
 * do not use memory.
 *
 * The test is skipped in four cases. The ANSI driver does not take wide
 * character parameters. SQLLEN has 32 bits. The program cannot allocate
 * the value. The driver accepts the euro sign alone, which means that it
 * sends wide characters as UTF-8. That happens on Windows, where the
 * driver manager passes an ANSI connect to the driver as a wide
 * character one. It also happens when the driver is built without a
 * wide character converter, as on macOS.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define EURO_SIGN	0x20ac

static SQLRETURN
exec_with_param(HSTMT hstmt, SQLWCHAR *value, SQLLEN *len)
{
	SQLRETURN	rc;

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_WCHAR,		/* value type */
						  SQL_WLONGVARCHAR,	/* param type */
						  0,				/* column size */
						  0,				/* dec digits */
						  value,			/* param value ptr */
						  *len,				/* buffer len */
						  len				/* StrLen_or_IndPtr */);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT octet_length(?::text)",
					   SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		SQLFreeStmt(hstmt, SQL_CLOSE);
	return rc;
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLWCHAR   *value = NULL;
	SQLWCHAR	euro = EURO_SIGN;
	SQLLEN		len = sizeof(euro);

	test_connect_ext("ConnSettings=set client_encoding to SQL_ASCII");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	if (!IsAnsi() && sizeof(SQLLEN) > 4 &&
		!SQL_SUCCEEDED(exec_with_param(hstmt, &euro, &len)))
	{
		/* shifted in two steps, since SQLULEN may have only 32 bits */
		len = (SQLLEN) (((SQLULEN) 1 << 16) << 16);
		value = calloc(1, (size_t) len + sizeof(SQLWCHAR));
	}
	if (NULL == value)
		printf("Skipped, the test needs a 64-bit driver that converts"
			   " wide characters with the C library\n");
	else
	{
		value[0] = EURO_SIGN;
		rc = exec_with_param(hstmt, value, &len);
		if (SQL_SUCCEEDED(rc))
		{
			printf("BUG: 4 GiB wide character parameter accepted\n");
			exit(1);
		}
		print_diag("4 GiB wide character parameter refused",
				   SQL_HANDLE_STMT, hstmt);
		free(value);
	}

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
