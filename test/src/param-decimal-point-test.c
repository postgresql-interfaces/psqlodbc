/*
 * Test that a character value bound to a float or numeric parameter is sent
 * without modifying the application's buffer.
 *
 * In a locale whose decimal separator is not '.', the driver replaces the
 * separator in such a value with '.', which is what the server reads. It
 * must do that in a copy, not in the application's buffer: the buffer of an
 * input parameter is the application's data and need not even be writable.
 * It can be a string constant or a file mapped read-only.
 *
 * The separator is only replaced in such a locale, so the test switches
 * LC_NUMERIC to the first one it finds on the system. The value it sends is
 * a number as the driver itself returns it in character form, so the
 * expected output is the same with every separator, also when no locale
 * with a decimal comma is installed and the test runs in the "C" locale. It
 * cannot find the defect then.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>

#include "common.h"

/* locales with a decimal comma: glibc, macOS and the BSDs, then Windows */
static const char *const comma_locales[] = {
	"de_DE.UTF-8",
	"de_DE.utf8",
	"fr_FR.UTF-8",
	"fr_FR.utf8",
	"de_DE",
	"fr_FR",
	"de-DE",
	"German_Germany",
	NULL
};

static void
use_decimal_comma_locale(void)
{
	int		i;

	for (i = 0; comma_locales[i]; i++)
	{
		if (setlocale(LC_NUMERIC, comma_locales[i]) &&
			strcmp(localeconv()->decimal_point, ",") == 0)
			return;
	}
	setlocale(LC_NUMERIC, "C");
}

/*
 * Send 'value' as the parameter of 'sql' and print the result. 'length' is
 * the parameter's length, or SQL_NTS.
 */
static void
test_param(HSTMT hstmt, const char *sql, SQLSMALLINT sqltype,
		   const char *value, SQLLEN length, BOOL describe)
{
	SQLRETURN	rc;
	char		param[20];
	char		before[sizeof(param)];
	SQLLEN		cbParam = length;
	char		result[20];
	SQLLEN		ind;

	/*
	 * Bytes follow the value in the buffer. With a length, they are not
	 * part of the value, and the first of them is not a terminator.
	 */
	memset(param, 'x', sizeof(param));
	param[sizeof(param) - 1] = '\0';
	memcpy(param, value, strlen(value) + (SQL_NTS == length ? 1 : 0));
	memcpy(before, param, sizeof(param));

	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	if (describe)
	{
		SQLSMALLINT	dtype, decdigits, nullable;
		SQLULEN		colsize;

		/* let the driver learn the parameter's type from the server */
		rc = SQLDescribeParam(hstmt, 1, &dtype, &colsize, &decdigits,
							  &nullable);
		CHECK_STMT_RESULT(rc, "SQLDescribeParam failed", hstmt);
	}
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_CHAR,	/* value type */
						  sqltype,		/* param type */
						  20,			/* column size */
						  0,			/* dec digits */
						  param,		/* param value ptr */
						  sizeof(param),	/* buffer len */
						  &cbParam		/* StrLen_or_IndPtr */);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLExecute(hstmt);
	if (SQL_SUCCEEDED(rc))
	{
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_CHAR, result, sizeof(result), &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		printf("result %s, ", result);
	}
	else
		print_diag("SQLExecute failed", SQL_HANDLE_STMT, hstmt);

	if (memcmp(param, before, sizeof(param)) == 0)
		printf("parameter buffer unchanged\n");
	else
		printf("parameter buffer was modified\n");

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		value[20];
	SQLLEN		ind;
	SQLUSMALLINT supported;

	use_decimal_comma_locale();

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/*
	 * One and a half as the driver writes it, with the decimal separator
	 * of the locale: "1,5" or "1.5".
	 */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT CAST(1.5 AS float8)",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, value, sizeof(value), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	if (strlen(value) != 3)
	{
		printf("unexpected value \"%s\"\n", value);
		exit(1);
	}

	printf("SQL_C_CHAR -> SQL_DOUBLE\n");
	test_param(hstmt, "SELECT CAST(CAST(? AS float8) * 2 AS integer)",
			   SQL_DOUBLE, value, SQL_NTS, FALSE);
	test_param(hstmt, "SELECT CAST(CAST(? AS float8) * 2 AS integer)",
			   SQL_DOUBLE, value, 3, FALSE);

	printf("SQL_C_CHAR -> SQL_REAL\n");
	test_param(hstmt, "SELECT CAST(CAST(? AS float4) * 2 AS integer)",
			   SQL_REAL, value, SQL_NTS, FALSE);
	test_param(hstmt, "SELECT CAST(CAST(? AS float4) * 2 AS integer)",
			   SQL_REAL, value, 3, FALSE);

	/*
	 * A character parameter that the driver knows to be numeric, once it
	 * has asked the server. SQLDescribeParam is not supported in
	 * UseServerSidePrepare=0 mode.
	 */
	printf("SQL_C_CHAR -> SQL_VARCHAR, described as numeric\n");
	rc = SQLGetFunctions(conn, SQL_API_SQLDESCRIBEPARAM, &supported);
	CHECK_CONN_RESULT(rc, "SQLGetFunctions failed", conn);
	if (supported)
	{
		test_param(hstmt, "SELECT CAST(CAST(? AS numeric) * 2 AS integer)",
				   SQL_VARCHAR, value, SQL_NTS, TRUE);
		test_param(hstmt, "SELECT CAST(CAST(? AS numeric) * 2 AS integer)",
				   SQL_VARCHAR, value, 3, TRUE);
	}
	else
		printf("Skipped, SQLDescribeParam is not supported\n");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
