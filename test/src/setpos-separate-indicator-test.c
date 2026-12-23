/*
 * Test SQLSetPos(SQL_UPDATE) and SQLSetPos(SQL_ADD) with columns whose
 * indicator is not the same variable as their length.
 *
 * SQLBindCol sets SQL_DESC_OCTET_LENGTH_PTR and SQL_DESC_INDICATOR_PTR of
 * a column to one pointer, SQLSetDescRec takes two. With two, a fetched
 * NULL is reported in the indicator alone: the buffer and the length are
 * left as they were, so they describe the value of an earlier row.
 * Writing the row back must write NULL again, not that value.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define ROWSET	2

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLHDESC	ard;
	SQLINTEGER	id[ROWSET], views[ROWSET];
	char		note[ROWSET][32];
	SQLLEN		id_len[ROWSET], views_len[ROWSET], note_len[ROWSET];
	SQLLEN		id_ind[ROWSET], views_ind[ROWSET], note_ind[ROWSET];
	SQLULEN		fetched = 0;
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE setpos_indicator"
		"(id int4 primary key, views int4, note text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO setpos_indicator VALUES"
		" (1, 0, 'first note'), (2, 0, NULL), (3, 0, NULL),"
		" (4, 0, 'fourth note')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) ROWSET, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROWS_FETCHED_PTR failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, views, note FROM setpos_indicator ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/*
	 * Fill the buffers and the lengths. A fetched NULL leaves them as they
	 * are, so a NULL row of the first rowset keeps "stale" and 5.
	 */
	for (i = 0; i < ROWSET; i++)
	{
		strcpy(note[i], "stale");
		note_len[i] = 5;
	}

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_APP_ROW_DESC, &ard, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr APP_ROW_DESC failed", hstmt);
	rc = SQLSetDescRec(ard, 1, SQL_C_SLONG, 0, sizeof(id[0]), 0, 0,
					   id, id_len, id_ind);
	CHECK_STMT_RESULT(rc, "SQLSetDescRec failed", hstmt);
	rc = SQLSetDescRec(ard, 2, SQL_C_SLONG, 0, sizeof(views[0]), 0, 0,
					   views, views_len, views_ind);
	CHECK_STMT_RESULT(rc, "SQLSetDescRec failed", hstmt);
	rc = SQLSetDescRec(ard, 3, SQL_C_CHAR, 0, sizeof(note[0]), 0, 0,
					   note, note_len, note_ind);
	CHECK_STMT_RESULT(rc, "SQLSetDescRec failed", hstmt);

	/*
	 * Add 1 to views of every row and write each rowset back. In the
	 * second rowset the NULL comes where the first rowset had a value.
	 */
	while (rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0), SQL_SUCCEEDED(rc))
	{
		for (i = 0; i < (int) fetched; i++)
		{
			printf("fetched: %d, note is %s\n", (int) id[i],
				   SQL_NULL_DATA == note_ind[i] ? "NULL" : note[i]);
			views[i]++;
		}
		rc = SQLSetPos(hstmt, 0, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);
	}
	if (rc != SQL_NO_DATA)
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	/* a new row, with a NULL where the buffer holds another row's note */
	id[0] = 5;
	views[0] = 0;
	id_ind[0] = views_ind[0] = 0;
	strcpy(note[0], "first note");
	note_len[0] = strlen(note[0]);
	note_ind[0] = SQL_NULL_DATA;
	rc = SQLSetPos(hstmt, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos ADD failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) 1, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, views, note FROM setpos_indicator ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
