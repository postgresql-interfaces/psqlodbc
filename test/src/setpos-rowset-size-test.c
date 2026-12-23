/*
 * Test that SQLSetPos() works on the rowset of the last fetch when the
 * rowset size has been changed since then.
 *
 * A new SQL_ATTR_ROW_ARRAY_SIZE takes effect with the next fetch. Until
 * then the bound arrays only have to hold the rowset that was fetched. A
 * SQLSetPos() that goes by the new size writes or reads past the end of
 * those arrays, and updates or deletes rows that are not in the rowset.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define FETCHED_ROWS	2
#define NEXT_FETCH_ROWS	6

static HSTMT
open_cursor(SQLULEN concurrency)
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
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM rowset_size_test ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	return hstmt;
}

static void
set_row_array_size(HSTMT hstmt, SQLULEN rows)
{
	SQLRETURN	rc;

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) rows, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
}

static void
print_table(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		ids[100];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT string_agg(id::text, ' ' ORDER BY id) "
					   "FROM rowset_size_test", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, ids, sizeof(ids), NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("ids in the table: %s\n", ids);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/*
 * SQL_REFRESH on a read-only cursor. The first FETCHED_ROWS elements of
 * each array hold the fetched rowset. The elements after them stand for
 * other memory that belongs to the application, which SQLSetPos() must
 * not change.
 */
static void
refresh_rowset(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLINTEGER	id[NEXT_FETCH_ROWS];
	SQLLEN		ind[NEXT_FETCH_ROWS];
	SQLUSMALLINT status[NEXT_FETCH_ROWS];
	int			i;

	for (i = 0; i < NEXT_FETCH_ROWS; i++)
	{
		id[i] = -1;
		ind[i] = -1;
		status[i] = 0xFFFF;
	}

	hstmt = open_cursor(SQL_CONCUR_READ_ONLY);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_STATUS_PTR, status, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_STATUS_PTR failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	set_row_array_size(hstmt, FETCHED_ROWS);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("fetched: %d %d\n", (int) id[0], (int) id[1]);

	/* for the next fetch */
	set_row_array_size(hstmt, NEXT_FETCH_ROWS);
	rc = SQLSetPos(hstmt, 0, SQL_REFRESH, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(0, SQL_REFRESH) failed", hstmt);
	printf("SQLSetPos(0, SQL_REFRESH) succeeded\n");
	for (i = FETCHED_ROWS; i < NEXT_FETCH_ROWS; i++)
	{
		if (id[i] != -1 || ind[i] != -1 || status[i] != 0xFFFF)
			printf("row %d: overwritten\n", i + 1);
	}

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/*
 * SQL_ADD on an updatable cursor. Only the rows of the rowset are to be
 * inserted, not what follows them in the array.
 */
static void
add_rowset(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLINTEGER	id[NEXT_FETCH_ROWS];
	SQLLEN		ind[NEXT_FETCH_ROWS];
	int			i;

	hstmt = open_cursor(SQL_CONCUR_ROWVER);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	set_row_array_size(hstmt, FETCHED_ROWS);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("fetched: %d %d\n", (int) id[0], (int) id[1]);

	for (i = 0; i < NEXT_FETCH_ROWS; i++)
	{
		id[i] = 101 + i;
		ind[i] = 0;
	}
	set_row_array_size(hstmt, NEXT_FETCH_ROWS);
	rc = SQLSetPos(hstmt, 0, SQL_ADD, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(0, SQL_ADD) failed", hstmt);
	printf("SQLSetPos(0, SQL_ADD) succeeded\n");
	print_table();

	/* a single row past the end of the rowset */
	rc = SQLSetPos(hstmt, FETCHED_ROWS + 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("SQLSetPos(3, SQL_ADD) succeeded\n");
	else
		print_diag("SQLSetPos(3, SQL_ADD) failed", SQL_HANDLE_STMT, hstmt);
	print_table();

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/*
 * SQL_UPDATE and SQL_DELETE on an updatable cursor. The rows past the
 * end of the rowset were in an earlier rowset of the cursor.
 */
static void
update_and_delete_rowset(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLINTEGER	id[NEXT_FETCH_ROWS];
	SQLLEN		ind[NEXT_FETCH_ROWS];
	int			i;

	hstmt = open_cursor(SQL_CONCUR_ROWVER);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	set_row_array_size(hstmt, NEXT_FETCH_ROWS);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	set_row_array_size(hstmt, FETCHED_ROWS);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("fetched: %d %d\n", (int) id[0], (int) id[1]);

	for (i = 0; i < NEXT_FETCH_ROWS; i++)
	{
		id[i] = 201 + i;
		ind[i] = 0;
	}
	set_row_array_size(hstmt, NEXT_FETCH_ROWS);
	rc = SQLSetPos(hstmt, 0, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(0, SQL_UPDATE) failed", hstmt);
	printf("SQLSetPos(0, SQL_UPDATE) succeeded\n");
	print_table();

	rc = SQLSetPos(hstmt, 0, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(0, SQL_DELETE) failed", hstmt);
	printf("SQLSetPos(0, SQL_DELETE) succeeded\n");
	print_table();

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect_ext("UpdatableCursors=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE rowset_size_test "
					   "(id int PRIMARY KEY)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "INSERT INTO rowset_size_test "
					   "SELECT generate_series(1, 8)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	refresh_rowset();
	add_rowset();
	update_and_delete_rowset();

	test_disconnect();

	return 0;
}
