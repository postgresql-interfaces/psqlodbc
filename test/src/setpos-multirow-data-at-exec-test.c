#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/*
 * Tests SQLSetPos(SQL_UPDATE) and SQLBulkOperations(SQL_ADD) on a whole
 * rowset in which every row has a data-at-execution column.  The
 * application shows a page of notes, edits all of them and saves the page
 * with one call, does the same with the next page, and then adds a page of
 * new notes.  SQLParamData must ask for the note of each row in turn, and
 * the autocommit connection must have no uncommitted changes afterwards.
 */
#define PAGE_SIZE 2

static HSTMT hstmt = SQL_NULL_HSTMT;
static SQLINTEGER id[PAGE_SIZE];
static SQLLEN id_ind[PAGE_SIZE];
static char note[PAGE_SIZE][64];
static SQLLEN note_ind[PAGE_SIZE];
static SQLULEN rows_fetched;

/*
 * Send the notes of the page at execution time: rc is what SQLSetPos or
 * SQLBulkOperations returned.
 */
static void
send_notes(SQLRETURN rc)
{
	PTR			token = NULL;

	if (rc == SQL_NEED_DATA)
		rc = SQLParamData(hstmt, &token);
	while (rc == SQL_NEED_DATA)
	{
		/* the token is the bound buffer of the note the driver asks for */
		printf("sending \"%s\"\n", (char *) token);
		rc = SQLPutData(hstmt, token, strlen((char *) token));
		if (SQL_SUCCEEDED(rc))
			rc = SQLParamData(hstmt, &token);
	}

	if (SQL_SUCCEEDED(rc))
		printf("saved the page\n");
	else
	{
		printf("could not save the page\n");
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
}

static void
edit_and_save_page(void)
{
	SQLULEN		row;

	for (row = 0; row < rows_fetched; row++)
	{
		snprintf(note[row], sizeof(note[row]), "new note %d", (int) id[row]);
		note_ind[row] = SQL_DATA_AT_EXEC;
		id_ind[row] = SQL_COLUMN_IGNORE;
	}

	send_notes(SQLSetPos(hstmt, 0, SQL_UPDATE, SQL_LOCK_NO_CHANGE));
}

static void
add_page(int first_id)
{
	int			row;

	for (row = 0; row < PAGE_SIZE; row++)
	{
		id[row] = first_id + row;
		id_ind[row] = 0;
		snprintf(note[row], sizeof(note[row]), "added note %d", (int) id[row]);
		note_ind[row] = SQL_DATA_AT_EXEC;
	}

	send_notes(SQLBulkOperations(hstmt, SQL_ADD));
}

static void
print_uncommitted_changes(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	char		answer[8];
	SQLLEN		answer_ind;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt2, (SQLCHAR *)
					   "SELECT CASE WHEN txid_current_if_assigned() IS NULL "
					   "THEN 'no' ELSE 'yes' END", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt2);
	rc = SQLFetch(hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt2);
	rc = SQLGetData(hstmt2, 1, SQL_C_CHAR, answer, sizeof(answer), &answer_ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt2);
	printf("uncommitted changes left open: %s\n", answer);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	int			page;

	/* Keep what was printed before a crash. */
	setvbuf(stdout, NULL, _IONBF, 0);

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE notes"
					   "(id int4 primary key, note text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "INSERT INTO notes SELECT g, 'old note' "
					   "FROM generate_series(1, 4) g", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) PAGE_SIZE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &rows_fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, note, sizeof(note[0]), note_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id, note FROM notes ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	for (page = 1; page <= 2; page++)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		printf("page %d\n", page);
		edit_and_save_page();
		print_uncommitted_changes();
	}

	printf("new page\n");
	add_page(5);
	print_uncommitted_changes();

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) 1, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id, note FROM notes ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	test_disconnect();

	return 0;
}
