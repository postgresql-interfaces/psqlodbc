/*
 * Test SQLBulkOperations() on a statement that the driver did not parse
 * when it was executed.
 *
 * The driver parses an updatable SELECT at execution. It does not parse a
 * query that starts with WITH. It makes the cursor of that query
 * read-only, even when the application asked for an updatable cursor.
 * PGAPI_BulkOperations() must refuse an operation on a read-only cursor
 * before a function that it calls parses the statement. That parse
 * allocates the statement's field information, or reallocates it when the
 * columns were described before. The function that is about to use the
 * field information then holds an address from before the parse. The
 * INSERT or UPDATE also runs before the operation fails.
 *
 * Each operation is run on a plain SELECT, where it succeeds, and on the
 * same SELECT after a WITH clause, where it must fail with HY092 and
 * must not change the table.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define MAX_COLUMNS		8
#define BOOKMARK_SIZE	16

#define SELECT_NOTES	"SELECT id, note FROM bulkop_notes ORDER BY id"
#define WITH_SELECT_NOTES	"WITH w AS (SELECT 1) " SELECT_NOTES

static void
create_notes(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE bulkop_notes "
					   "(id int, note text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "INSERT INTO bulkop_notes "
					   "VALUES (1, 'one'), (2, 'two'), (3, 'three')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
print_notes(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id, note FROM bulkop_notes ORDER BY id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/* Run the query on a static SQL_CONCUR_ROWVER cursor with bookmarks */
static HSTMT
open_cursor(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr USE_BOOKMARKS failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	return hstmt;
}

/* Fetch the bookmarks of the table's three rows through the plain SELECT */
static void
fetch_bookmarks(char bookmarks[3][BOOKMARK_SIZE])
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	char		bookmark[BOOKMARK_SIZE];
	SQLLEN		bookmark_ind;
	int			i;

	hstmt = open_cursor(SELECT_NOTES);
	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmark, sizeof(bookmark),
					&bookmark_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	for (i = 0; i < 3; i++)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		memcpy(bookmarks[i], bookmark, sizeof(bookmark));
	}
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

/*
 * Run the query, as an editable grid does: describe the columns if asked to,
 * bind a value to each of them and apply the operation. A bookmark names
 * the row for SQL_UPDATE_BY_BOOKMARK.
 */
static void
bulk_operation(const char *label, const char *sql, BOOL describe,
			   SQLSMALLINT operation, char *bookmark)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLSMALLINT	numcols;
	SQLCHAR		colname[64];
	SQLSMALLINT	colname_len, datatype, decdigits, nullable;
	SQLULEN		colsize;
	char		cell[MAX_COLUMNS][20];
	SQLLEN		cell_ind[MAX_COLUMNS];
	SQLLEN		bookmark_ind = BOOKMARK_SIZE;
	int			i;

	printf("%s:", label);

	hstmt = open_cursor(sql);
	rc = SQLNumResultCols(hstmt, &numcols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);
	if (numcols > MAX_COLUMNS)
	{
		printf(" too many columns\n");
		exit(1);
	}

	for (i = 0; i < numcols; i++)
	{
		if (describe)
		{
			rc = SQLDescribeCol(hstmt, i + 1, colname, sizeof(colname),
								&colname_len, &datatype, &colsize,
								&decdigits, &nullable);
			CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
			printf(" %s", colname);
		}

		snprintf(cell[i], sizeof(cell[i]), "%d",
				 (SQL_ADD == operation ? 10 : 20) + i);
		cell_ind[i] = SQL_NTS;
		rc = SQLBindCol(hstmt, i + 1, SQL_C_CHAR, cell[i], sizeof(cell[i]),
						&cell_ind[i]);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	}
	if (bookmark)
	{
		rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmark, BOOKMARK_SIZE,
						&bookmark_ind);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	}
	printf("\n");
	fflush(stdout);

	rc = SQLBulkOperations(hstmt, operation);
	if (SQL_SUCCEEDED(rc))
		printf("SQLBulkOperations succeeded\n");
	else
		print_diag("SQLBulkOperations failed", SQL_HANDLE_STMT, hstmt);
	fflush(stdout);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int main(int argc, char **argv)
{
	char		bookmarks[3][BOOKMARK_SIZE];

	test_connect();
	create_notes();

	bulk_operation("SQL_ADD, SELECT, described columns", SELECT_NOTES, TRUE,
				   SQL_ADD, NULL);
	bulk_operation("SQL_ADD, WITH query, described columns",
				   WITH_SELECT_NOTES, TRUE, SQL_ADD, NULL);
	bulk_operation("SQL_ADD, WITH query", WITH_SELECT_NOTES, FALSE,
				   SQL_ADD, NULL);

	print_notes();
	test_disconnect();

	/*
	 * The driver does not keep keys for the rows of the WITH query. Without
	 * the read-only check in PGAPI_BulkOperations(), the driver reaches the
	 * UPDATE only in declare/fetch mode, where it takes the keys from the
	 * bookmark. So the test passes the bookmarks that the plain SELECT
	 * returns for the same rows.
	 */
	test_connect_ext("UseDeclareFetch=1;Fetch=1");
	create_notes();
	fetch_bookmarks(bookmarks);

	bulk_operation("SQL_UPDATE_BY_BOOKMARK, SELECT, described columns",
				   SELECT_NOTES, TRUE, SQL_UPDATE_BY_BOOKMARK, bookmarks[0]);
	bulk_operation("SQL_UPDATE_BY_BOOKMARK, WITH query, described columns",
				   WITH_SELECT_NOTES, TRUE, SQL_UPDATE_BY_BOOKMARK,
				   bookmarks[1]);
	bulk_operation("SQL_UPDATE_BY_BOOKMARK, WITH query", WITH_SELECT_NOTES,
				   FALSE, SQL_UPDATE_BY_BOOKMARK, bookmarks[2]);

	print_notes();
	test_disconnect();

	return 0;
}
