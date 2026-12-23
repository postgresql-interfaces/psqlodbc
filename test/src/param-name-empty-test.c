#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/*
 * Test SQL_DESC_NAME of an IPD record set from counted bytes.
 *
 * This function acts as an application that gets "name=value" requests as
 * counted bytes without a terminating NUL. It names parameter 1 with the
 * bytes before '=', binds the bytes after it, and calls the SQL function
 * greet(). A name of 0 bytes must be stored as an empty name, without
 * reading the bytes that follow it.
 */
static void
greet(HSTMT hstmt, const char *text)
{
	SQLRETURN	rc;
	SQLHDESC	ipd;
	SQLCHAR		stored_name[256];
	size_t		request_len = strlen(text);
	char	   *request;
	char	   *equals;
	SQLINTEGER	name_len;
	SQLCHAR    *value;
	SQLLEN		value_len;

	/* exactly request_len bytes: the request does not end with a NUL */
	request = malloc(request_len);
	memcpy(request, text, request_len);

	equals = memchr(request, '=', request_len);
	name_len = equals - request;
	value = (SQLCHAR *) equals + 1;
	value_len = request + request_len - (char *) value;

	printf("\n-- request \"%s\", name of %d bytes\n", text, (int) name_len);

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_CHAR,	/* value type */
						  SQL_VARCHAR,	/* param type */
						  20,			/* column size */
						  0,			/* dec digits */
						  value,		/* param value ptr */
						  value_len,	/* buffer len */
						  &value_len	/* StrLen_or_IndPtr */);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_IMP_PARAM_DESC, &ipd, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);

	rc = SQLSetDescField(ipd, 1, SQL_DESC_NAME, request, name_len);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLSetDescField failed", SQL_HANDLE_DESC, ipd);
		exit(1);
	}

	rc = SQLGetDescField(ipd, 1, SQL_DESC_NAME, stored_name,
						 sizeof(stored_name), NULL);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLGetDescField failed", SQL_HANDLE_DESC, ipd);
		exit(1);
	}
	printf("SQL_DESC_NAME: \"%s\"\n", stored_name);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "{call greet(?)}", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("SQLExecDirect failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	free(request);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "create or replace function greet(who text) "
					   "returns text as $$ select 'hello ' || who $$"
					   " language sql", SQL_NTS);
	CHECK_STMT_RESULT(rc, "create function greet failed", hstmt);

	greet(hstmt, "who=bob");
	greet(hstmt, "=bob");

	test_disconnect();

	return 0;
}
