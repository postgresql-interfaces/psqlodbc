/*
 * Test positioning a scrollable cursor from the end of the result before
 * the end has been read, with and without UseDeclareFetch.
 *
 * With UseDeclareFetch=1 the driver sends "move all" to learn the number
 * of rows. That leaves the server's cursor behind the last row, while the
 * driver's row cache holds the first block. A rowset that starts in
 * that block, or directly behind it, must be read from where the block
 * ends, and not with a FETCH from the end of the result. Otherwise rows
 * are missing, and on an updatable cursor a row added through the cursor
 * is returned in the place of existing rows, so its bookmarks belong to
 * other rows.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

/* the last rowset, 100..109, starts in the first block of Fetch=100 rows */
#define NROWS	109
#define ROWSET	10

static SQLINTEGER bookmarks[ROWSET];
static SQLLEN bookmark_inds[ROWSET];
static SQLINTEGER ids[ROWSET];
static SQLLEN id_inds[ROWSET];
static SQLULEN rows_fetched;

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
set_rowset_size(HSTMT hstmt, SQLULEN size)
{
	SQLRETURN	rc;

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) size, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
}

static HSTMT
open_static_cursor(SQLULEN concurrency)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) concurrency, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr USE_BOOKMARKS failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &rows_fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROWS_FETCHED_PTR failed", hstmt);
	set_rowset_size(hstmt, ROWSET);
	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmarks,
					sizeof(bookmarks[0]), bookmark_inds);
	CHECK_STMT_RESULT(rc, "SQLBindCol 0 failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, ids, 0, id_inds);
	CHECK_STMT_RESULT(rc, "SQLBindCol 1 failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM last_test ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	return hstmt;
}

static void
close_cursor(HSTMT hstmt)
{
	SQLRETURN	rc;

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
fetch_and_print(HSTMT hstmt, const char *label, SQLSMALLINT orientation,
				SQLLEN offset)
{
	SQLRETURN	rc;
	SQLULEN		i;

	rc = SQLFetchScroll(hstmt, orientation, offset);
	printf("%s:", label);
	if (rc == SQL_NO_DATA)
		printf(" no data");
	else
	{
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		for (i = 0; i < rows_fetched; i++)
			printf(" %d", (int) ids[i]);
	}
	printf("\n");
}

static void
add_row(HSTMT hstmt, SQLINTEGER id)
{
	SQLRETURN	rc;

	set_rowset_size(hstmt, 1);
	ids[0] = id;
	id_inds[0] = 0;
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_ADD failed", hstmt);
	set_rowset_size(hstmt, ROWSET);
}

static void
delete_by_bookmark(HSTMT hstmt, SQLINTEGER bookmark)
{
	SQLRETURN	rc;

	set_rowset_size(hstmt, 1);
	bookmarks[0] = bookmark;
	bookmark_inds[0] = sizeof(bookmarks[0]);
	rc = SQLBulkOperations(hstmt, SQL_DELETE_BY_BOOKMARK);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_DELETE_BY_BOOKMARK failed",
					  hstmt);
}

static void
print_deleted_ids(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[200];
	char		deleted[100];
	SQLLEN		deleted_ind;

	snprintf(sql, sizeof(sql),
			 "SELECT coalesce(string_agg(g::text, ' '), 'none') "
			 "FROM generate_series(1, %d) g "
			 "WHERE g NOT IN (SELECT id FROM last_test)", NROWS + 1);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, deleted, sizeof(deleted),
					&deleted_ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("row deleted from the table: %s\n", deleted);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
run_test(char *options)
{
	HSTMT		hstmt;
	char		sql[200];
	SQLINTEGER	chosen_bookmark;
	SQLINTEGER	chosen_id;

	printf("options: %s\n", options);
	test_connect_ext(options);
	snprintf(sql, sizeof(sql),
			 "CREATE TEMPORARY TABLE last_test (id int4 PRIMARY KEY);"
			 "INSERT INTO last_test SELECT generate_series(1, %d)", NROWS);
	exec_sql(sql);

	/* the last rowset starts in the cached block and ends behind it */
	hstmt = open_static_cursor(SQL_CONCUR_READ_ONLY);
	fetch_and_print(hstmt, "read-only last page", SQL_FETCH_LAST, 0);
	close_cursor(hstmt);

	/*
	 * The rowset is in the cached block, and the next one starts directly
	 * behind it.
	 */
	hstmt = open_static_cursor(SQL_CONCUR_READ_ONLY);
	fetch_and_print(hstmt, "read-only page 19 rows from the end",
					SQL_FETCH_ABSOLUTE, -19);
	fetch_and_print(hstmt, "read-only next page", SQL_FETCH_NEXT, 0);
	close_cursor(hstmt);

	/*
	 * The same with a row added through the cursor. A bookmark fetched
	 * with a row must name that row also after scrolling away and back.
	 */
	hstmt = open_static_cursor(SQL_CONCUR_ROWVER);
	add_row(hstmt, NROWS + 1);
	fetch_and_print(hstmt, "updatable last page", SQL_FETCH_LAST, 0);
	chosen_bookmark = bookmarks[2];
	chosen_id = ids[2];
	fetch_and_print(hstmt, "updatable previous page", SQL_FETCH_PRIOR, 0);
	fetch_and_print(hstmt, "updatable next page", SQL_FETCH_NEXT, 0);
	delete_by_bookmark(hstmt, chosen_bookmark);
	printf("row chosen for deletion: %d\n", (int) chosen_id);
	close_cursor(hstmt);

	print_deleted_ids();
	test_disconnect();
}

int
main(int argc, char **argv)
{
	run_test("UseDeclareFetch=0");
	run_test("UseDeclareFetch=1;Fetch=100");	/* Fetch=100 is the default */

	return 0;
}
