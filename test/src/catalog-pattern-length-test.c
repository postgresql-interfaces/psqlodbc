/*
 * Test that the catalog functions refuse a search pattern too long to
 * escape.
 *
 * The escaped form of a pattern can take four bytes for each byte of the
 * pattern. A pattern of 2^29 bytes passed with SQL_NTS gives an escaped
 * size that does not fit in an int. Each function must fail with an
 * error, and must not search as if it were called without a pattern.
 *
 * catalog-pattern-length_1.out is the output on Windows, where the calls
 * fail with HY090 and not with the driver's HY001.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define PATTERN_LEN ((size_t) 1 << 29)

static HSTMT hstmt = SQL_NULL_HSTMT;

static void
report(const char *func, SQLRETURN rc)
{
	SQLCHAR		sqlstate[6] = "";
	SQLINTEGER	nativeerror;
	SQLCHAR		message[200];
	SQLSMALLINT	textlen;

	if (SQL_SUCCEEDED(rc))
		printf("%s succeeded\n", func);
	else
	{
		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, &nativeerror,
					  message, sizeof(message), &textlen);
		printf("%s failed with SQLSTATE %s\n", func, (char *) sqlstate);
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	SQLCHAR	   *pattern;

	pattern = malloc(PATTERN_LEN + 1);
	if (!pattern)
	{
		printf("malloc failed\n");
		exit(1);
	}
	memset(pattern, 'a', PATTERN_LEN);
	pattern[PATTERN_LEN] = '\0';

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	rc = SQLTables(hstmt, NULL, 0, NULL, 0, pattern, SQL_NTS, NULL, 0);
	report("SQLTables", rc);

	rc = SQLColumns(hstmt, NULL, 0, NULL, 0, (SQLCHAR *) "pg_class",
					SQL_NTS, pattern, SQL_NTS);
	report("SQLColumns", rc);

	rc = SQLColumnPrivileges(hstmt, NULL, 0, NULL, 0,
							 (SQLCHAR *) "pg_class", SQL_NTS,
							 pattern, SQL_NTS);
	report("SQLColumnPrivileges", rc);

	rc = SQLProcedures(hstmt, NULL, 0, NULL, 0, pattern, SQL_NTS);
	report("SQLProcedures", rc);

	rc = SQLProcedureColumns(hstmt, NULL, 0, NULL, 0, pattern, SQL_NTS,
							 NULL, 0);
	report("SQLProcedureColumns", rc);

	rc = SQLTablePrivileges(hstmt, NULL, 0, NULL, 0, pattern, SQL_NTS);
	report("SQLTablePrivileges", rc);

	free(pattern);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLFreeHandle failed", SQL_HANDLE_STMT, hstmt);
		exit(1);
	}

	test_disconnect();

	return 0;
}
