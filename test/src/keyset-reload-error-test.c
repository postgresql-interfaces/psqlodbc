/*
 * Test a keyset-driven cursor whose rows cannot be re-read.
 *
 * The driver reads the rows of a keyset-driven cursor again by their keys,
 * a block of rows at a time, with one query for each block. When one of
 * these queries fails, the fetch must fail with the server's error and
 * the cursor must keep its keyset. The error reply must not become the
 * result of the statement.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static SQLINTEGER	id, per_part;
static SQLLEN		id_ind, per_part_ind;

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
open_cursor(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_SLONG, &per_part, 0, &per_part_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
}

static void
close_cursor(HSTMT hstmt)
{
	SQLRETURN	rc;

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_READ_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_FORWARD_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
}

/* Read forward until the end of the cursor or an error */
static void
read_forward(HSTMT hstmt)
{
	SQLRETURN	rc;
	int			nrows = 0;

	while (rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0), SQL_SUCCEEDED(rc))
		nrows++;
	printf("read %d rows\n", nrows);
	if (rc != SQL_NO_DATA)
		print_diag("SQLFetchScroll failed", SQL_HANDLE_STMT, hstmt);
}

static void
print_row_count(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLLEN		rowcount;

	rc = SQLRowCount(hstmt, &rowcount);
	CHECK_STMT_RESULT(rc, "SQLRowCount failed", hstmt);
	printf("row count of the cursor: %ld\n", (long) rowcount);
}

static void
fetch_row(HSTMT hstmt, long rownum)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, rownum);
	if (rc == SQL_NO_DATA)
	{
		printf("row %ld: no data\n", rownum);
		return;
	}
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLFetchScroll failed", SQL_HANDLE_STMT, hstmt);
		return;
	}
	printf("row %ld: %d\t%d\n", rownum, (int) id, (int) per_part);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;

	/* so that the lines printed before a crash are not lost */
	setvbuf(stdout, NULL, _IONBF, 0);

	/* the default; with UseDeclareFetch=1 a fetch does not re-read by key */
	test_connect_ext("UseDeclareFetch=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/*
	 * The rows are re-read 32 at a time, so the division by zero in row
	 * 101 fails the query for rows 97 to 101 after it has returned four
	 * rows.
	 */
	exec_sql(hstmt, "DROP TABLE IF EXISTS "
			 "reload_child, reload_parent, reload_plain");
	exec_sql(hstmt, "CREATE TABLE reload_parent "
			 "(id int PRIMARY KEY, total int, parts int)");
	exec_sql(hstmt, "CREATE TABLE reload_child () INHERITS (reload_parent)");
	exec_sql(hstmt, "INSERT INTO reload_parent "
			 "SELECT g, g * 100, 4 FROM generate_series(1, 100) g");
	exec_sql(hstmt, "INSERT INTO reload_parent VALUES (101, 1, 0)");

	printf("Opening a keyset-driven cursor on a table "
		   "with an inheritance child\n");
	open_cursor(hstmt, "SELECT id, total / parts FROM reload_parent");
	read_forward(hstmt);
	print_row_count(hstmt);

	printf("\nDeleting row 1 through the cursor\n");
	fetch_row(hstmt, 1);
	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos DELETE failed", hstmt);

	printf("\nFetching rows of the cursor\n");
	fetch_row(hstmt, 1);
	fetch_row(hstmt, 1000000);
	close_cursor(hstmt);

	printf("\nQuerying the first rows of the table\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM reload_parent ORDER BY id LIMIT 2",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * Without an inheritance child the rows are re-read with a prepared
	 * statement. Its PREPARE fails when a selected column is gone.
	 */
	exec_sql(hstmt, "CREATE TABLE reload_plain "
			 "(id int PRIMARY KEY, total int, parts int)");
	exec_sql(hstmt, "INSERT INTO reload_plain "
			 "SELECT g, g * 100, 4 FROM generate_series(1, 100) g");

	printf("\nOpening a keyset-driven cursor on a table without children\n");
	open_cursor(hstmt, "SELECT id, total / parts FROM reload_plain");

	printf("\nDropping a column of the cursor\n");
	exec_sql(hstmt2, "ALTER TABLE reload_plain DROP COLUMN parts");
	fetch_row(hstmt, 1);
	print_row_count(hstmt);
	close_cursor(hstmt);

	exec_sql(hstmt, "DROP TABLE reload_child, reload_parent, reload_plain");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
