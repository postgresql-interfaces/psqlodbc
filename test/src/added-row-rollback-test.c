/*
 * A row that was added and then updated through a cursor has to stay in
 * the cursor when something else in the transaction is rolled back: a
 * statement that fails and is rolled back alone (Protocol 7.4-2), or the
 * changes made after a savepoint. The bookmark of the row has to keep
 * naming that row. A row that was added after the savepoint has to go.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define BOOKMARK_SIZE	16

static HSTMT hstmt = SQL_NULL_HSTMT;
static HSTMT cursor = SQL_NULL_HSTMT;
static char bookmark[BOOKMARK_SIZE];
static SQLLEN bookmark_ind;
static SQLINTEGER id;
static SQLLEN id_ind;
static char note[32];
static SQLLEN note_ind;

static void
exec_ok(const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/* The table as another statement of the same transaction sees it. */
static void
print_table(const char *when)
{
	SQLRETURN	rc;
	char		rows[200];
	SQLLEN		rows_ind;

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT string_agg(id || '=' || note, ', ' ORDER BY id)"
					   " FROM added_row_test", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, rows, sizeof(rows), &rows_ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("  table %s: %s\n", when, rows);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/* Every row of the cursor, first to last. */
static void
print_cursor(const char *when)
{
	SQLRETURN	rc;
	const char *separator = " ";

	printf("  cursor %s:", when);
	rc = SQLFetchScroll(cursor, SQL_FETCH_FIRST, 0);
	while (SQL_SUCCEEDED(rc))
	{
		printf("%s%d=%s", separator, (int) id, note);
		separator = ", ";
		rc = SQLFetchScroll(cursor, SQL_FETCH_NEXT, 0);
	}
	if (rc != SQL_NO_DATA)
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", cursor);
	printf("\n");
}

/* rows 1 to 5 in the table, and a cursor with bookmarks over them */
static void
open_cursor(void)
{
	SQLRETURN	rc;

	exec_ok("TRUNCATE added_row_test");
	exec_ok("INSERT INTO added_row_test"
			" SELECT g, 'original' FROM generate_series(1, 5) g");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLBindCol(cursor, 0, SQL_C_VARBOOKMARK, bookmark, sizeof(bookmark),
					&bookmark_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLBindCol(cursor, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLBindCol(cursor, 2, SQL_C_CHAR, note, sizeof(note), &note_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLExecDirect(cursor, (SQLCHAR *)
					   "SELECT id, note FROM added_row_test ORDER BY id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", cursor);
}

static void
close_cursor(void)
{
	SQLRETURN	rc;

	rc = SQLFreeHandle(SQL_HANDLE_STMT, cursor);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", cursor);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
}

static void
add_row(SQLINTEGER new_id, const char *new_note)
{
	SQLRETURN	rc;

	id = new_id;
	id_ind = 0;
	strcpy(note, new_note);
	note_ind = SQL_NTS;
	rc = SQLBulkOperations(cursor, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations(SQL_ADD) failed", cursor);
}

/* leaves the bookmark of the row in bookmark */
static void
update_last_row(const char *new_note)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(cursor, SQL_FETCH_LAST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", cursor);
	strcpy(note, new_note);
	note_ind = SQL_NTS;
	rc = SQLSetPos(cursor, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(SQL_UPDATE) failed", cursor);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	char		bookmark_of_6[BOOKMARK_SIZE];
	SQLLEN		bookmark_of_6_ind;

	/*
	 * These are the defaults. 7.4-2 is spelled out for "make
	 * installcheck-all". Fetch is spelled out for case 3: with
	 * UseDeclareFetch=1 and a cache smaller than the result, the undo of
	 * a row's second update has a problem of its own and leaves the
	 * value of that update in the cursor.
	 */
	test_connect_ext("Protocol=7.4-2;Fetch=100");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_ok("CREATE TEMPORARY TABLE added_row_test"
			" (id int4 PRIMARY KEY, note text)");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	printf("Case 1: a row is added and updated,"
		   " then another statement fails\n");
	open_cursor();
	add_row(6, "draft");
	update_last_row("corrected");
	memcpy(bookmark_of_6, bookmark, sizeof(bookmark));
	bookmark_of_6_ind = bookmark_ind;
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "INSERT INTO added_row_test VALUES (1, 'duplicate key')",
					   SQL_NTS);
	printf("  INSERT of a duplicate key %s\n",
		   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	print_table("after the failed INSERT");
	print_cursor("after the failed INSERT");
	/* the bookmark of row 6 must not name the next row added */
	add_row(7, "second");
	memcpy(bookmark, bookmark_of_6, sizeof(bookmark));
	bookmark_ind = bookmark_of_6_ind;
	rc = SQLBulkOperations(cursor, SQL_DELETE_BY_BOOKMARK);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations(SQL_DELETE_BY_BOOKMARK) failed",
					  cursor);
	print_table("after adding row 7 and deleting row 6 by its bookmark");
	close_cursor();

	printf("Case 2: a row is added and updated"
		   " after a savepoint that is rolled back to\n");
	open_cursor();
	exec_ok("SAVEPOINT before_add");
	add_row(6, "draft");
	update_last_row("corrected");
	exec_ok("ROLLBACK TO before_add");
	print_table("after the rollback");
	print_cursor("after the rollback");
	close_cursor();

	printf("Case 3: only the second update of an added row is rolled back\n");
	open_cursor();
	add_row(6, "draft");
	update_last_row("corrected");
	exec_ok("SAVEPOINT before_second_update");
	update_last_row("corrected twice");
	exec_ok("ROLLBACK TO before_second_update");
	print_table("after the rollback");
	print_cursor("after the rollback");
	close_cursor();

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
