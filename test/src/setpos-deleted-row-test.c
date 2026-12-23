/*
 * Test positioned updates and deletes of a row that was already deleted
 * through the cursor. The row keeps its place in the rowset, but the
 * server may give its ctid to another row, so the driver must not
 * send a statement for it: a bulk SQLSetPos passes over the row, and the
 * operations that address the row itself fail with HY109.
 *
 * A row whose delete was rolled back is not deleted, and can be deleted
 * again.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define ROWSET	3

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
create_table(void)
{
	exec_sql("DROP TABLE IF EXISTS deletedrow");
	exec_sql("CREATE TEMPORARY TABLE deletedrow AS "
			 "SELECT g AS id, 'old'::text AS v FROM generate_series(1, 12) g");
}

static void
print_table(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT string_agg(id || '=' || v, ' ' ORDER BY id) "
		"FROM deletedrow WHERE id >= 10", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	printf("rows in the table afterwards\n");
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
print_rc(const char *what, SQLRETURN rc, HSTMT hstmt)
{
	SQLCHAR		sqlstate[6] = "";

	if (SQL_SUCCESS == rc)
		printf("%s: SQL_SUCCESS\n", what);
	else
	{
		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, NULL, NULL, 0, NULL);
		printf("%s: %s %s\n", what,
			   SQL_ERROR == rc ? "SQL_ERROR" : "SQL_SUCCESS_WITH_INFO",
			   sqlstate);
	}
}

/*
 * Free the slot of the row which the cursor deleted, and let a new row
 * take it.
 */
static void
reuse_slot(void)
{
	exec_sql("VACUUM deletedrow");
	exec_sql("INSERT INTO deletedrow VALUES (999, 'new')");
}

static HSTMT
open_cursor(void)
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
	return hstmt;
}

/*
 * Delete the last row of the rowset, and then run the operation on row
 * irow, or on the whole rowset if irow is 0. With rollback_delete the
 * delete of the last row is rolled back first.
 */
static void
test_setpos(const char *label, SQLUSMALLINT operation, SQLSETPOSIROW irow,
			int rollback_delete)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLINTEGER	id[ROWSET];
	SQLLEN		id_ind[ROWSET];
	char		v[ROWSET][20];
	SQLLEN		v_ind[ROWSET];
	int			i;

	printf("-- %s\n", label);

	create_table();
	if (rollback_delete)
	{
		rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
							   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
		CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);
	}

	hstmt = open_cursor();
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) ROWSET, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, v, sizeof(v[0]), v_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT id, v FROM deletedrow",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 10);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("rows in the rowset:");
	for (i = 0; i < ROWSET; i++)
		printf(" %d", (int) id[i]);
	printf("\n");

	/* delete the last row of the rowset */
	rc = SQLSetPos(hstmt, ROWSET, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos SQL_DELETE failed", hstmt);
	if (rollback_delete)
	{
		rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
		CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	}
	else
		reuse_slot();

	for (i = 0; i < ROWSET; i++)
	{
		strcpy(v[i], "changed");
		v_ind[i] = SQL_NTS;
	}
	rc = SQLSetPos(hstmt, irow, operation, SQL_LOCK_NO_CHANGE);
	print_rc("SQLSetPos", rc, hstmt);

	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	if (rollback_delete)
	{
		rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
							   (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
		CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);
	}
	print_table();
}

/*
 * Delete the last row of the table by its bookmark, and then run the
 * operation with the same bookmark. With scroll_away the cursor is moved
 * to the first row in between, which in declare/fetch mode with a small
 * Fetch puts the bookmarked row out of the driver's cache of keys.
 */
static void
test_bookmark(const char *label, SQLSMALLINT operation, int scroll_away)
{
	SQLRETURN	rc;
	HSTMT		hstmt;
	SQLINTEGER	id;
	SQLLEN		id_ind;
	char		v[20];
	SQLLEN		v_ind;
	char		bookmark[32];
	SQLLEN		bookmark_ind;
	char		saved_bookmark[32];
	SQLLEN		saved_bookmark_ind;

	printf("-- %s\n", label);

	create_table();

	hstmt = open_cursor();
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
						(SQLPOINTER) SQL_UB_VARIABLE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr USE_BOOKMARKS failed", hstmt);
	rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmark, sizeof(bookmark),
					&bookmark_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, v, sizeof(v), &v_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT id, v FROM deletedrow",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 12);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("bookmarked row: %d\n", (int) id);
	memcpy(saved_bookmark, bookmark, sizeof(bookmark));
	saved_bookmark_ind = bookmark_ind;

	if (scroll_away)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 1);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		printf("row in the rowset: %d\n", (int) id);
		memcpy(bookmark, saved_bookmark, sizeof(bookmark));
		bookmark_ind = saved_bookmark_ind;
	}

	rc = SQLBulkOperations(hstmt, SQL_DELETE_BY_BOOKMARK);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations SQL_DELETE_BY_BOOKMARK failed",
					  hstmt);
	reuse_slot();

	memcpy(bookmark, saved_bookmark, sizeof(bookmark));
	bookmark_ind = saved_bookmark_ind;
	id = 12;
	id_ind = 0;
	strcpy(v, "changed");
	v_ind = SQL_NTS;
	rc = SQLBulkOperations(hstmt, operation);
	print_rc("SQLBulkOperations", rc, hstmt);

	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	print_table();
}

int
main(int argc, char **argv)
{
	/* VACUUM needs the connection to be out of a transaction */
	test_connect_ext("UpdatableCursors=1;UseDeclareFetch=0");

	test_setpos("bulk SQL_DELETE after the last row was deleted",
				SQL_DELETE, 0, 0);
	test_setpos("bulk SQL_UPDATE after the last row was deleted",
				SQL_UPDATE, 0, 0);
	test_setpos("SQL_DELETE of the deleted row", SQL_DELETE, ROWSET, 0);
	test_setpos("SQL_UPDATE of the deleted row", SQL_UPDATE, ROWSET, 0);
	test_setpos("SQL_DELETE of a row whose delete was rolled back",
				SQL_DELETE, ROWSET, 1);
	test_bookmark("SQL_DELETE_BY_BOOKMARK of the deleted row",
				  SQL_DELETE_BY_BOOKMARK, 0);
	test_bookmark("SQL_UPDATE_BY_BOOKMARK of the deleted row",
				  SQL_UPDATE_BY_BOOKMARK, 0);

	test_disconnect();

	/*
	 * SQL_DELETE_BY_BOOKMARK and SQL_UPDATE_BY_BOOKMARK with a bookmark
	 * whose keys are not in the driver's cache, see test_bookmark()
	 */
	test_connect_ext("UpdatableCursors=1;UseDeclareFetch=1;Fetch=2");

	test_bookmark("SQL_DELETE_BY_BOOKMARK of the deleted row, declare/fetch",
				  SQL_DELETE_BY_BOOKMARK, 1);
	test_bookmark("SQL_UPDATE_BY_BOOKMARK of the deleted row, declare/fetch",
				  SQL_UPDATE_BY_BOOKMARK, 1);

	test_disconnect();
	return 0;
}
