/*
 * Test a rowset that starts on rows added with SQLBulkOperations(SQL_ADD)
 * in declare/fetch mode, when the FETCH sent for it returns no row because
 * the cursor is already at its end. Each added row must be returned once,
 * and SQLSetPos() must act on the row the application was shown.
 */

#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define ROWSET_SIZE	4

/* Print the ids above table_rows that are in the table. */
static void
printAddedRows(int table_rows)
{
	int			rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[100];
	SQLINTEGER	id;
	SQLLEN		id_ind;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	snprintf(sql, sizeof(sql),
			 "SELECT id FROM addedrows_test WHERE id > %d ORDER BY id",
			 table_rows);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	printf("added rows in the table:");
	while (SQL_SUCCEEDED(rc = SQLFetch(hstmt)))
		printf(" %d", (int) id);
	printf("\n");
	if (rc != SQL_NO_DATA)
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/*
 * Open a cursor on a table of table_rows rows, add ROWSET_SIZE rows through
 * it, scroll to them with the given fetch orientation, then delete the row
 * in the middle of the rowset with SQLSetPos(SQL_DELETE).
 */
static void
scrollToAddedRows(char *extraparams, int table_rows, SQLSMALLINT orientation)
{
	int			rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[100];
	SQLINTEGER	id[ROWSET_SIZE];
	SQLLEN		id_ind[ROWSET_SIZE];
	SQLULEN		rows_fetched;
	SQLULEN		i;

	printf("%s, %d rows, %s\n", extraparams, table_rows,
		   orientation == SQL_FETCH_ABSOLUTE ? "SQL_FETCH_ABSOLUTE" :
		   orientation == SQL_FETCH_NEXT ? "SQL_FETCH_NEXT" : "SQL_FETCH_LAST");
	test_connect_ext(extraparams);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE addedrows_test"
					   "(id int4 primary key)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	snprintf(sql, sizeof(sql),
			 "INSERT INTO addedrows_test SELECT generate_series(1, %d)",
			 table_rows);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) ROWSET_SIZE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &rows_fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id FROM addedrows_test ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	for (i = 0; i < ROWSET_SIZE; i++)
	{
		id[i] = table_rows + 1 + (SQLINTEGER) i;
		id_ind[i] = 0;
	}
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations failed", hstmt);
	printAddedRows(table_rows);

	if (orientation == SQL_FETCH_NEXT)
	{
		/*
		 * A rowset ends on the last row of the table, and the next one has
		 * the added rows.
		 */
		do
		{
			rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
			CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		} while (id[0] <= table_rows);
	}
	else
	{
		/* SQL_FETCH_LAST ignores the offset */
		rc = SQLFetchScroll(hstmt, orientation, table_rows + 1);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	}
	printf("rowset:");
	for (i = 0; i < rows_fetched; i++)
		printf(" %d", (int) id[i]);
	printf("\n");

	printf("delete row 2 of the rowset, id %d\n", (int) id[1]);
	rc = SQLSetPos(hstmt, 2, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos failed", hstmt);
	printAddedRows(table_rows);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();
}

int main(int argc, char **argv)
{
	/* Fetch=100 is the default: the driver caches 100 rows at a time */
	scrollToAddedRows("UseDeclareFetch=1;Fetch=100", 150, SQL_FETCH_ABSOLUTE);
	/* the rowsets and the row cache both end on the last row of the table */
	scrollToAddedRows("UseDeclareFetch=1;Fetch=100", 200, SQL_FETCH_NEXT);
	/*
	 * With Fetch no larger than the rowset, the last rowset has only added
	 * rows.
	 */
	scrollToAddedRows("UseDeclareFetch=1;Fetch=4", 150, SQL_FETCH_LAST);

	return 0;
}
