/*
 * Test that a data source name enclosed in braces selects the same data
 * source as the plain name.
 *
 * A value may be enclosed in braces (see docs/config.html), and the
 * driver manager finds the data source that DSN={name} names. The driver
 * has to remove the braces as well before it reads the settings of the
 * data source. A data source called "{name}" does not exist, and the
 * driver does not treat a missing data source as an error. With the
 * braces left in, the driver would use its default for every setting of
 * the data source, SSLmode included, and would not report an error.
 *
 * Each case connects with only the DSN keyword, so the database can only
 * come from the data source, and reads it back. It then
 * connects once more with the completed connection string, which has to
 * name the same data source.
 *
 * connstring-braced-dsn_1.out is the output on Windows: there the driver
 * manager fails DSN={name} with IM002, so the two cases with braces are
 * rejected.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static SQLHENV	henv = SQL_NULL_HENV;

static void
print_database(SQLHDBC hdbc)
{
	SQLRETURN	rc;
	SQLHSTMT	hstmt = SQL_NULL_HSTMT;
	SQLCHAR		dbname[256];
	SQLLEN		ind = 0;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle(SQL_HANDLE_STMT) failed", hdbc);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT current_database()",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, dbname, sizeof(dbname), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);

	printf("connected, database=[%s]\n", (char *) dbname);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* Returns the completed connection string in outstr, empty on failure */
static void
try_connect(const char *label, const char *connstr,
			SQLCHAR *outstr, SQLSMALLINT outsize)
{
	SQLRETURN	rc;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLSMALLINT	len = 0;

	outstr[0] = '\0';

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}

	printf("%s: ", label);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  outstr, outsize, &len, SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("rejected", SQL_HANDLE_DBC, hdbc);
		outstr[0] = '\0';
		SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
		return;
	}
	print_database(hdbc);

	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

int
main(void)
{
	SQLRETURN	rc;
	char		connstr[1024];
	SQLCHAR		outstr[2048];
	SQLCHAR		dummy[2048];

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

	/* The name as it is written in the list of data sources */
	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	try_connect("plain", connstr, outstr, sizeof(outstr));
	try_connect("plain, completed string", (char *) outstr,
				dummy, sizeof(dummy));

	/* The same name enclosed in braces */
	snprintf(connstr, sizeof(connstr), "DSN={%s}", get_test_dsn());
	try_connect("braces", connstr, outstr, sizeof(outstr));
	try_connect("braces, completed string", (char *) outstr,
				dummy, sizeof(dummy));

	SQLFreeHandle(SQL_HANDLE_ENV, henv);

	return 0;
}
