/*
 * Test SQLBulkOperations() on cursors the driver can't update.
 *
 * The driver parses the first command of a statement only. After
 * SQLMoreResults() its table isn't the one the current result was read
 * from, so a row added to the second result of a batch must be refused,
 * not inserted into the table of the first SELECT. A row added through a
 * read-only cursor must be refused as well, with HY092. A fetch by bookmark
 * on the second result needs a keyset the driver doesn't have, and must
 * fail with HYC00.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
print_table(const char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[100];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	snprintf(sql, sizeof(sql), "SELECT id, name FROM %s ORDER BY id", table);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	printf("%s:\n", table);
	print_result(hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/* Add a row through the open cursor and show where it went. */
static void
add_row(HSTMT hstmt, SQLINTEGER new_id, const char *new_name)
{
	SQLRETURN	rc;
	SQLUINTEGER	concurrency;
	SQLINTEGER	id = new_id;
	char		name[64];
	SQLLEN		id_ind = 0;
	SQLLEN		name_ind = SQL_NTS;

	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						&concurrency, SQL_IS_UINTEGER, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr CONCURRENCY failed", hstmt);
	printf("concurrency: %s\n",
		   concurrency == SQL_CONCUR_READ_ONLY ? "read-only" : "updatable");

	strcpy(name, new_name);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLBulkOperations(hstmt, SQL_ADD);
	if (SQL_SUCCEEDED(rc))
		printf("SQL_ADD succeeded\n");
	else
		print_diag("SQL_ADD failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	print_table("bulkadd_admins");
	print_table("bulkadd_visitors");
}

/*
 * Fetch the row of a bookmark through the open cursor. The bookmark is made
 * up: the call must be refused before the driver reads it.
 */
static void
fetch_by_bookmark(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLINTEGER	bookmark = 1;
	SQLLEN		bookmark_ind = sizeof(bookmark);
	SQLINTEGER	id = 0;
	char		name[64] = "";
	SQLLEN		id_ind = 0;
	SQLLEN		name_ind = 0;

	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, &bookmark, sizeof(bookmark),
					&bookmark_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLBulkOperations(hstmt, SQL_FETCH_BY_BOOKMARK);
	if (SQL_SUCCEEDED(rc))
		printf("SQL_FETCH_BY_BOOKMARK succeeded: %d %s\n", (int) id, name);
	else
		print_diag("SQL_FETCH_BY_BOOKMARK failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE bulkadd_admins (id int, name text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE bulkadd_visitors (id int, name text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO bulkadd_admins VALUES (1, 'root')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO bulkadd_visitors VALUES (2, 'guest')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);

	printf("-- the second result of a batch\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM bulkadd_admins; "
		"SELECT id, name FROM bulkadd_visitors", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLMoreResults(hstmt);
	CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
	add_row(hstmt, 50, "mallory");

	/* the batch must not leave the statement handle read-only */
	printf("-- one SELECT on the same statement handle\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM bulkadd_visitors", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	add_row(hstmt, 3, "alice");

	printf("-- a read-only cursor\n");
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_READ_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM bulkadd_visitors", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	add_row(hstmt, 4, "bob");

	printf("-- fetch by bookmark on the second result of a batch\n");
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr USE_BOOKMARKS failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, name FROM bulkadd_admins; "
		"SELECT id, name FROM bulkadd_visitors", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLMoreResults(hstmt);
	CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
	fetch_by_bookmark(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
