/*
 * Test SQLSetPos() after a block fetch that failed.
 *
 * A fetch moves the rowset first and reads the rows afterwards. When it
 * fails, the application has the rows of the previous rowset in its
 * buffers. A row number passed to SQLSetPos() would mean a row of that
 * rowset, but the driver does not have that rowset any more. SQLSetPos()
 * must fail. It must not operate on the row with that number in the
 * rowset that the failed fetch was going to return. This also holds for
 * row number 0, which means all the rows of the rowset.
 */
#include <stdio.h>
#include <stdlib.h>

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
print_table(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT string_agg(id::text, ' ' ORDER BY id) FROM fetcherror",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	printf("rows in the table afterwards\n");
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Fetches three rowsets, makes the second one fail with "spoil" and
 * fetches it again. Then tries to delete row "irow" of the rowset.
 */
static void
setpos_after_failed_fetch(const char *label, const char *spoil,
						  SQLSETPOSIROW irow)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id[ROWSET];
	SQLSCHAR	val[ROWSET];
	SQLLEN		id_ind[ROWSET], val_ind[ROWSET];
	int			i;

	printf("-- %s\n", label);

	exec_sql("DROP TABLE IF EXISTS fetcherror");
	/* a keyset-driven cursor takes a serial column as the key */
	exec_sql("CREATE TEMPORARY TABLE fetcherror "
			 "(id serial PRIMARY KEY, qty int)");
	exec_sql("INSERT INTO fetcherror (qty) "
			 "SELECT 10 FROM generate_series(1, 9)");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) ROWSET, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_STINYINT, val, 0, val_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt,
		(SQLCHAR *) "SELECT id, 1000 / qty FROM fetcherror", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	for (i = 0; i < 3; i++)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll NEXT failed", hstmt);
	}
	printf("rows in the rowset:");
	for (i = 0; i < ROWSET; i++)
		printf(" %d", (int) id[i]);
	printf("\n");

	exec_sql(spoil);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_PRIOR, 0);
	if (SQL_SUCCEEDED(rc))
	{
		printf("SQLFetchScroll PRIOR did not fail\n");
		exit(1);
	}
	printf("SQLFetchScroll PRIOR failed\n");

	rc = SQLSetPos(hstmt, irow, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("SQLSetPos %d SQL_DELETE succeeded\n", (int) irow);
	else
		print_diag("SQLSetPos failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	print_table();
}

int
main(int argc, char **argv)
{
	test_connect_ext("UseDeclareFetch=0");

	/* the first row of the rowset cannot be read again: division by zero */
	setpos_after_failed_fetch("the rows of the rowset can't be reloaded",
		"UPDATE fetcherror SET qty = 0 WHERE id = 4", 2);
	/* the second row of the rowset does not fit in SQL_C_STINYINT */
	setpos_after_failed_fetch("a row of the rowset can't be converted",
		"UPDATE fetcherror SET qty = 1 WHERE id = 5", 1);
	/* row number 0 is not limited by the number of rows fetched */
	setpos_after_failed_fetch(
		"a row of the rowset can't be converted, bulk operation",
		"UPDATE fetcherror SET qty = 1 WHERE id = 5", 0);

	test_disconnect();
	return 0;
}
