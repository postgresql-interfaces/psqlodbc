/*
 * Test {fn convert(expr, type)} whose first argument starts with a digit
 * or a minus sign but is not a numeric literal. Such an argument must not
 * be put between quotes: with a parameter that the driver substitutes
 * itself (UseServerSidePrepare=0) the quotes of the parameter value would
 * end the added quote, and the value would be run as SQL.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
run_query(const char *sql, SQLSMALLINT sqltype, char *param)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbParam = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	printf("\nQuery: %s\n", sql);
	if (param)
	{
		printf("Param: %s\n", param);
		rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, sqltype,
							  20, 0, param, 0, &cbParam);
		CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	}
	fflush(stdout);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		printf("SQLExecDirect failed\n");
	fflush(stdout);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	test_connect_ext("UseServerSidePrepare=0");

	/* Numeric literals */
	run_query("SELECT 1 + {fn convert(7, SQL_INTEGER)}", 0, NULL);
	run_query("SELECT 1 + {fn convert( -7 , SQL_INTEGER)}", 0, NULL);
	run_query("SELECT {fn convert(-1.5e1, SQL_VARCHAR)} || 'x'", 0, NULL);

	/* Expressions that begin like a number */
	run_query("SELECT {fn convert(1 || 'a''b', SQL_VARCHAR)}", 0, NULL);
	run_query("SELECT 1 + {fn convert(-?, SQL_INTEGER)}", SQL_INTEGER, "7");
	run_query("SELECT 1 + {fn convert(-?, SQL_INTEGER)}", SQL_INTEGER, "-7");

	/* The parameter values must stay data */
	run_query("SELECT 1 + {fn convert(-?, SQL_INTEGER)}", SQL_INTEGER,
			  "::\"char\"::int, 666 --");
	run_query("SELECT {fn convert(0 || ?, SQL_VARCHAR)}", SQL_VARCHAR,
			  "|| $$injected$$ --");

	test_disconnect();
	return 0;
}
