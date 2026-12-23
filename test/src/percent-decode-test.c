/*
 * Test percent decoding in connection-string values.
 *
 * Malformed percent escapes should not be decoded.  Before the fix,
 * pqopt=application_name=% reached conv_from_hex("%") and triggered
 * sanitizer-detected undefined behavior while SQLDriverConnect() parsed the
 * connection string.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
check_pqopt_value(const char *label, const char *application_name)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLCHAR		outstr[256];
	SQLSMALLINT	outlen = 0;
	char		connstr[1024];

	snprintf(connstr, sizeof(connstr), "DSN=%s;pqopt=application_name=%s",
			 get_test_dsn(), application_name);

	rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &henv);
	if (!SQL_SUCCEEDED(rc))
	{
		fprintf(stderr, "SQLAllocHandle(SQL_HANDLE_ENV) failed\n");
		exit(1);
	}

	rc = SQLSetEnvAttr(henv, SQL_ATTR_ODBC_VERSION,
					   (SQLPOINTER) SQL_OV_ODBC3, 0);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLSetEnvAttr failed", SQL_HANDLE_ENV, henv);
		exit(1);
	}

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}

	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  outstr, sizeof(outstr), &outlen,
						  SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLDriverConnect failed", SQL_HANDLE_DBC, hdbc);
		exit(1);
	}
	SQLDisconnect(hdbc);

	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
	SQLFreeHandle(SQL_HANDLE_ENV, henv);

	printf("%s: ok\n", label);
}

/*
 * Connect with the pqopt value and print the application_name that the
 * server got.
 */
static void
print_application_name(const char *label, const char *pqopt)
{
	SQLRETURN	rc;
	SQLHSTMT	hstmt = SQL_NULL_HSTMT;
	SQLCHAR		name[256];
	SQLLEN		ind;
	char		opts[1024];

	snprintf(opts, sizeof(opts), "pqopt=%s", pqopt);
	test_connect_ext(opts);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle failed", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT current_setting('application_name')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, name, sizeof(name), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("%s: application_name=%s\n", label, (char *) name);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
}

int
main(void)
{
	check_pqopt_value("truncated percent", "%");
	check_pqopt_value("one hex digit", "%A");
	check_pqopt_value("non-hex escape", "%G1");
	check_pqopt_value("valid percent escape", "%20");
	/*
	 * The options after a %00 must reach libpq. libpq takes the last of
	 * two values for a keyword, so the second application_name shows it.
	 */
	print_application_name("an option after %00",
						   "application_name=first%00+"
						   "application_name%3Dsecond");
	/*
	 * %00 must not be decoded: the NUL would cut off the rest of the value,
	 * here the closing quote, and libpq would refuse the string.
	 */
	check_pqopt_value("NUL escape", "'a%00b'");

	return 0;
}
