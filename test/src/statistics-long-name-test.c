/*
 * Test catalog calls that leave a used statement handle without a
 * result and without SQL text.
 *
 * SQLStatisticsW passes the UTF-8 byte count of the table name on as an
 * SQLSMALLINT. For a name longer than SHRT_MAX bytes the count wraps
 * negative and the name reads as absent, which SQLStatistics must report
 * as an error: the driver manager forwards SQLNumResultCols only after a
 * call that succeeded.
 *
 * A failed SQLExecute after SQLTables also leaves the handle without
 * text. SQLNumResultCols on it must fail. It must also return to the
 * caller: for a statement without text, QB_initialize() never
 * finishes sizing a buffer.
 *
 * statistics-long-name_1.out is the output of the ANSI driver.
 * statistics-long-name_2.out is the output on Windows: SQLExecute fails
 * there too, and SQLNumResultCols then succeeds, because the handle keeps
 * the SQLTables result.
 */
#include <stdio.h>
#include <stdlib.h>
#ifndef WIN32
#include <signal.h>
#include <unistd.h>
#endif

#include "common.h"
#include <sqlucode.h>

/* U+4E2D is three bytes in UTF-8: 10923 of them make 32769 bytes */
#define TOO_LONG_CHARS	10923

/* Seconds that SQLNumResultCols may take; the test fails after that. */
#define DESCRIBE_LIMIT	60

#ifndef WIN32
static void
describe_timeout(int sig)
{
	static const char msg[] = "SQLNumResultCols did not return\n";

	(void) sig;
	(void) write(STDOUT_FILENO, msg, sizeof(msg) - 1);
	_exit(1);
}
#endif

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
statistics_long_name(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLWCHAR   *table_name;
	int			i;

	table_name = malloc((TOO_LONG_CHARS + 1) * sizeof(SQLWCHAR));
	if (NULL == table_name)
	{
		printf("out of memory\n");
		exit(1);
	}
	for (i = 0; i < TOO_LONG_CHARS; i++)
		table_name[i] = 0x4e2d;
	table_name[TOO_LONG_CHARS] = 0;

	rc = SQLStatisticsW(hstmt, NULL, 0, NULL, 0, table_name, SQL_NTS,
						SQL_INDEX_ALL, SQL_QUICK);
	if (SQL_SUCCEEDED(rc))
		printf("SQLStatisticsW with %d characters succeeded\n",
			   TOO_LONG_CHARS);
	else
	{
		printf("SQLStatisticsW with %d characters failed\n",
			   TOO_LONG_CHARS);
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	free(table_name);
}

static void
execute_after_tables(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLSMALLINT	ncols;

	rc = SQLTables(hstmt, NULL, 0, NULL, 0,
				   (SQLCHAR *) "no_such_table", SQL_NTS, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	rc = SQLExecute(hstmt);
	printf("SQLExecute after SQLTables %s\n",
		   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");

#ifndef WIN32
	signal(SIGALRM, describe_timeout);
	alarm(DESCRIBE_LIMIT);
#endif
	rc = SQLNumResultCols(hstmt, &ncols);
#ifndef WIN32
	alarm(0);
#endif
	if (SQL_SUCCEEDED(rc))
		printf("SQLNumResultCols succeeded\n");
	else
	{
		printf("SQLNumResultCols failed\n");
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	setvbuf(stdout, NULL, _IONBF, 0);

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* make hstmt a used handle */
	exec_sql(hstmt, "SELECT 1");

	if (IsAnsi())
		printf("SQLStatisticsW skipped, it must reach the Unicode driver\n");
	else
		statistics_long_name(hstmt);

	execute_after_tables(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
