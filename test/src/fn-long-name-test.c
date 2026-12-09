/*
 * Test the ODBC scalar function escape, {fn name(...)}, with a name that
 * the driver has no translation for and that is longer than the buffer
 * the driver looks names up in. The name must reach the server whole:
 * its beginning can be the name of another object.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* 63 bytes, 70 with the schema */
#define WHOLE_NAME	"public.fn_escape_with_a_name_longer_than_the_key_buffer" \
	"_of_the_driver_"
/* the first 64 bytes of it */
#define CUT_NAME	"public.fn_escape_with_a_name_longer_than_the_key_buffer" \
	"_of_the_d"
/* 63 bytes, 65 with the correlation name */
#define LONG_COLUMN	"a_column_with_a_name_of_the_greatest_length_that_a" \
	"_server_takes"

static void
execute(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
execute_and_print(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	printf("\nQuery: %s\n", sql);
	fflush(stdout);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("SQLExecDirect failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	execute(hstmt, "CREATE OR REPLACE FUNCTION " WHOLE_NAME
			"(text) RETURNS text"
			" AS $$ SELECT 'the whole name: ' || $1 $$ LANGUAGE sql");
	execute(hstmt, "CREATE OR REPLACE FUNCTION " CUT_NAME "(text) RETURNS text"
			" AS $$ SELECT 'the cut name: ' || $1 $$ LANGUAGE sql");

	/* in plain SQL, for comparison */
	execute_and_print(hstmt, "SELECT " WHOLE_NAME "('plain')");
	/* with arguments */
	execute_and_print(hstmt, "SELECT {fn " WHOLE_NAME "('escape')}");
	execute_and_print(hstmt,
					  "SELECT {fn " WHOLE_NAME " ({fn UCASE('nested')}) }");
	/* without arguments, which leaves the name as it is too */
	execute_and_print(hstmt, "SELECT {fn v." LONG_COLUMN " }"
					  " FROM (SELECT 'no arguments' AS " LONG_COLUMN ") v");

	execute(hstmt, "DROP FUNCTION " WHOLE_NAME "(text)");
	execute(hstmt, "DROP FUNCTION " CUT_NAME "(text)");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
