/*
 * Test that SQLSetPos(SQL_REFRESH) refreshes the rows it is asked to.
 *
 * The driver copies a refreshed row into the bound buffers with the
 * function that fetches the next row of a rowset, so the statement must be
 * positioned on the row before the refreshed one first. Otherwise the
 * buffers of the refreshed row receive the data of a following row, and a
 * SQLSetPos(SQL_UPDATE) after the refresh stores the other row's values.
 *
 * Each refresh is preceded by overwriting the bound buffers and the row
 * status array, and followed by printing them. The test also checks that
 * a refresh leaves the cursor where it was, for SQLGetData and for the
 * next fetch.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define ROWSET_SIZE	3

static SQLINTEGER	id[ROWSET_SIZE];
static char			t[ROWSET_SIZE][20];
static SQLLEN		ind_id[ROWSET_SIZE], ind_t[ROWSET_SIZE];
static SQLUSMALLINT	rowStatus[ROWSET_SIZE];
static SQLULEN		rowsFetched;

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
clobber_buffers(void)
{
	int		i;

	for (i = 0; i < ROWSET_SIZE; i++)
	{
		id[i] = -1;
		strcpy(t[i], "clobbered");
		ind_id[i] = ind_t[i] = SQL_NTS;
		rowStatus[i] = 999;
	}
}

static void
print_buffers(const char *label, SQLULEN nrows)
{
	SQLULEN	i;

	printf("%s:", label);
	for (i = 0; i < nrows; i++)
		printf(" [%d, %s, status %d]",
			   (int) id[i], t[i], (int) rowStatus[i]);
	printf("\n");
}

static void
fetch_next(HSTMT hstmt)
{
	SQLRETURN	rc;

	clobber_buffers();
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	if (rc == SQL_NO_DATA)
	{
		printf("fetched: no data\n");
		return;
	}
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	print_buffers("fetched", rowsFetched);
}

static void
refresh(HSTMT hstmt, SQLSETPOSIROW irow, SQLULEN nrows)
{
	SQLRETURN	rc;
	char		label[40];

	clobber_buffers();
	rc = SQLSetPos(hstmt, irow, SQL_REFRESH, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(SQL_REFRESH) failed", hstmt);
	snprintf(label, sizeof(label), "refreshed row %d", (int) irow);
	print_buffers(label, nrows);
}

/* Read the current row with SQLGetData, through the column not bound */
static void
print_current_row(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLINTEGER	val;
	SQLLEN		ind;

	rc = SQLGetData(hstmt, 3, SQL_C_LONG, &val, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("the current row is %d\n", (int) val);
}

static HSTMT
open_cursor(SQLULEN cursor_type, SQLULEN rowset_size)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLUINTEGER	actual_type;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) cursor_type, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) rowset_size, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_STATUS_PTR,
						(SQLPOINTER) rowStatus, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_STATUS_PTR failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR,
						(SQLPOINTER) &rowsFetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROWS_FETCHED_PTR failed", hstmt);

	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, id, 0, ind_id);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, t, sizeof(t[0]), ind_t);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, t, id FROM setpos_refresh_tab ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) &actual_type, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);
	printf("\ncursor_type=%d, rowset of %d\n",
		   (int) actual_type, (int) rowset_size);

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
test_cursor(SQLULEN cursor_type)
{
	SQLRETURN	rc;
	HSTMT		hstmt;

	exec_sql("UPDATE setpos_refresh_tab SET t = 'row ' || id");

	/*
	 * A rowset of one row, as with SQLFetch. Refresh the row, change one
	 * of its columns and write the buffers back.
	 */
	hstmt = open_cursor(cursor_type, 1);
	fetch_next(hstmt);
	fetch_next(hstmt);
	refresh(hstmt, 1, 1);
	print_current_row(hstmt);
	strcpy(t[0], "updated 2");
	ind_t[0] = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(SQL_UPDATE) failed", hstmt);
	/* the next fetch goes on behind the refreshed row */
	fetch_next(hstmt);
	close_cursor(hstmt);

	/* A single row of a rowset, and the whole rowset */
	hstmt = open_cursor(cursor_type, ROWSET_SIZE);
	fetch_next(hstmt);
	fetch_next(hstmt);
	refresh(hstmt, 2, ROWSET_SIZE);
	print_current_row(hstmt);
	/* a keyset-driven cursor sees the changes made by others */
	exec_sql("UPDATE setpos_refresh_tab SET t = 'changed 5' WHERE id = 5");
	refresh(hstmt, 0, ROWSET_SIZE);
	print_current_row(hstmt);
	fetch_next(hstmt);
	close_cursor(hstmt);

	/* only the refreshed and updated row has been written */
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, t FROM setpos_refresh_tab WHERE id < 4 ORDER BY id",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	close_cursor(hstmt);
}

static void
test_connection(char *extraparams)
{
	printf("%s\n", extraparams);
	test_connect_ext(extraparams);

	/* the auto-increment column lets the driver use a keyset-driven cursor */
	exec_sql("CREATE TEMPORARY TABLE setpos_refresh_tab"
			 " (id serial primary key, t text)");
	exec_sql("INSERT INTO setpos_refresh_tab"
			 " SELECT g FROM generate_series(1, 10) g");

	test_cursor(SQL_CURSOR_STATIC);
	test_cursor(SQL_CURSOR_KEYSET_DRIVEN);

	test_disconnect();
}

int main(int argc, char **argv)
{
	/*
	 * The rows are copied from the whole result, or with UseDeclareFetch=1
	 * from the cache of the rows last fetched through the server's cursor.
	 * With Fetch=4 the cache ends inside the second rowset. A keyset-driven
	 * cursor is replaced by a static one with UseDeclareFetch=1.
	 */
	test_connection("UseDeclareFetch=0");
	printf("\n");
	test_connection("UseDeclareFetch=1;Fetch=4");

	return 0;
}
