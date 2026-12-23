/*
 * Test SQLBulkOperations() on a rowset of more than 65536 rows. A row past
 * position 65535 must be added, and updated by bookmark, with the value bound
 * at its own position in the application's arrays. Its status must be
 * reported at that position. The same is true for a delete by bookmark.
 *
 * Only position 0 and the last position, 65536, have a value. The column is
 * SQL_IGNORE at all positions between them. The driver does not send a
 * statement to the server for a row without a value to write. A delete
 * sends one DELETE for each position. The driver refuses to delete a row
 * twice through the cursor, so for the delete the table has one row for
 * each position.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define NUM_ROWS		65537
#define LAST			(NUM_ROWS - 1)
#define BOOKMARK_LEN	16		/* the driver's largest bookmark */
#define NOT_SET			999

static SQLINTEGER	vals[NUM_ROWS];
static SQLLEN		val_inds[NUM_ROWS];
static char			bookmarks[NUM_ROWS][BOOKMARK_LEN];
static SQLLEN		bookmark_inds[NUM_ROWS];
static SQLUSMALLINT	row_status[NUM_ROWS];

static const char *
status_name(SQLUSMALLINT status)
{
	switch (status)
	{
		case SQL_ROW_ADDED:
			return "SQL_ROW_ADDED";
		case SQL_ROW_UPDATED:
			return "SQL_ROW_UPDATED";
		case SQL_ROW_DELETED:
			return "SQL_ROW_DELETED";
		case SQL_ROW_SUCCESS_WITH_INFO:
			return "SQL_ROW_SUCCESS_WITH_INFO";
		case SQL_ROW_ERROR:
			return "SQL_ROW_ERROR";
		case NOT_SET:
			return "not set";
		default:
			return "unexpected status";
	}
}

/* Bind first_val at position 0 and last_val at position LAST only */
static void
set_values(SQLINTEGER first_val, SQLINTEGER last_val)
{
	int			i;

	for (i = 0; i < NUM_ROWS; i++)
	{
		vals[i] = -1;
		val_inds[i] = SQL_IGNORE;
		row_status[i] = NOT_SET;
	}
	vals[0] = first_val;
	vals[LAST] = last_val;
	val_inds[0] = val_inds[LAST] = sizeof(SQLINTEGER);
}

static void
print_outcome(const char *operation, SQLRETURN rc)
{
	printf("%s returned %s\n", operation,
		   SQL_SUCCESS == rc ? "SQL_SUCCESS" : "SQL_SUCCESS_WITH_INFO");
	printf("status at position 0: %s, at position %d: %s\n",
		   status_name(row_status[0]), LAST, status_name(row_status[LAST]));
}

static void
print_table(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, val FROM bulk_large_rowset ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* Add the rows that make the table as long as the rowset */
static void
add_rows_between(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[100];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	snprintf(sql, sizeof(sql), "INSERT INTO bulk_large_rowset (val) "
			 "SELECT 0 FROM generate_series(1, %d)", NUM_ROWS - 2);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE bulk_large_rowset "
		"(id serial PRIMARY KEY, val int4)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr USE_BOOKMARKS failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) (SQLULEN) NUM_ROWS, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_STATUS_PTR,
						(SQLPOINTER) row_status, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_STATUS_PTR failed", hstmt);
	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmarks, BOOKMARK_LEN,
					bookmark_inds);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, vals, 0, val_inds);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	/* Add 100 from position 0 and 200 from the last position */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT val FROM bulk_large_rowset ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	set_values(100, 200);
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_ADD failed", hstmt);
	print_outcome("SQL_ADD", rc);
	print_table();
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * Fetch the bookmarks of the two rows into positions 0 and 1. Then name
	 * the second row at the last position, and update the first row to 101
	 * from position 0 and the second row to 201 from the last position.
	 */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT val FROM bulk_large_rowset ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	memcpy(bookmarks[LAST], bookmarks[1], BOOKMARK_LEN);
	bookmark_inds[LAST] = bookmark_inds[1];
	for (i = 1; i < LAST; i++)
	{
		memcpy(bookmarks[i], bookmarks[0], BOOKMARK_LEN);
		bookmark_inds[i] = bookmark_inds[0];
	}
	set_values(101, 201);
	rc = SQLBulkOperations(hstmt, SQL_UPDATE_BY_BOOKMARK);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_UPDATE_BY_BOOKMARK failed",
					  hstmt);
	print_outcome("SQL_UPDATE_BY_BOOKMARK", rc);
	print_table();

	/*
	 * Add a row for each position between 0 and LAST, fetch the bookmarks
	 * of all the rows, and delete every row from its own position.
	 */
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	add_rows_between();
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT val FROM bulk_large_rowset ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	set_values(0, 0);
	rc = SQLBulkOperations(hstmt, SQL_DELETE_BY_BOOKMARK);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_DELETE_BY_BOOKMARK failed",
					  hstmt);
	print_outcome("SQL_DELETE_BY_BOOKMARK", rc);
	print_table();
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	test_disconnect();
	return 0;
}
