/*
 * An autocommit application reads with UseDeclareFetch=1 and Protocol=7.4-0.
 * When a query fails, it frees its statements and goes on using the
 * connection, which must work.
 */
#include <stdio.h>

#include "common.h"

/* Fetch=10: row 5 is in the first block, row 50 in the fifth */
#define CONNECTION_OPTIONS "UseDeclareFetch=1;Fetch=10;Protocol=7.4-0"

static void
print_outcome(const char *step, HSTMT hstmt, SQLRETURN rc)
{
	SQLCHAR		sqlstate[6] = "";
	SQLCHAR		message[256];

	if (SQL_SUCCEEDED(rc))
	{
		printf("%s: ok\n", step);
		return;
	}
	SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, NULL,
				  message, sizeof(message), NULL);
	printf("%s: SQLSTATE=%s\n", step, (char *) sqlstate);
}

static HSTMT
alloc_stmt(void)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	return hstmt;
}

/* What the application does after the failure: all statements are freed. */
static void
run_select_then_rollback_then_select(void)
{
	HSTMT		hstmt = alloc_stmt();
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 1", SQL_NTS);
	print_outcome("SELECT 1 after closing", hstmt, rc);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	printf("SQLEndTran(SQL_ROLLBACK) returned %d\n", rc);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 1", SQL_NTS);
	print_outcome("SELECT 1 after SQLEndTran", hstmt, rc);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* One statement reads 100 rows; the server fails on row bad_row. */
static void
error_while_reading(int bad_row)
{
	HSTMT		hstmt;
	SQLRETURN	rc;
	char		sql[100];

	printf("case: error on row %d\n", bad_row);
	test_connect_ext(CONNECTION_OPTIONS);

	hstmt = alloc_stmt();
	snprintf(sql, sizeof(sql),
			 "SELECT 100 / (g - %d) FROM generate_series(1, 100) g", bad_row);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	while (SQL_SUCCEEDED(rc))
		rc = SQLFetch(hstmt);
	print_outcome("reading", hstmt, rc);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	run_select_then_rollback_then_select();
	test_disconnect();
}

/* A second statement fails while the first one's cursor is open. */
static void
error_in_nested_query(void)
{
	HSTMT		outer, inner;
	SQLRETURN	rc;

	printf("case: error in nested query\n");
	test_connect_ext(CONNECTION_OPTIONS);

	outer = alloc_stmt();
	rc = SQLExecDirect(outer, (SQLCHAR *)
					   "SELECT g FROM generate_series(1, 100) g", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", outer);
	rc = SQLFetch(outer);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", outer);

	inner = alloc_stmt();
	rc = SQLExecDirect(inner, (SQLCHAR *) "SELECT 1 / 0", SQL_NTS);
	print_outcome("nested query", inner, rc);
	SQLFreeHandle(SQL_HANDLE_STMT, inner);
	SQLFreeHandle(SQL_HANDLE_STMT, outer);

	run_select_then_rollback_then_select();
	test_disconnect();
}

int
main(void)
{
	error_while_reading(5);		/* SQLExecDirect fails */
	error_while_reading(50);	/* SQLFetch fails */
	error_in_nested_query();
	return 0;
}
