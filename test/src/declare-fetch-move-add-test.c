/*
 * Test adding a row through an updatable server-side cursor
 * (UseDeclareFetch=1) after a backward scroll has failed because the
 * MOVE BACKWARD the driver sent moved the cursor fewer rows than asked.
 *
 * The rowset asked for by the failed scroll is larger than the row cache,
 * and the cache is not enlarged when the MOVE fails. The driver must not
 * take that rowset size as the size of its cache: if it does, the added
 * row is taken to lie within the cache and its key is stored past the end
 * of the keyset.
 *
 * That write is not visible in the output, so the test catches it only
 * under a memory checker such as valgrind, AddressSanitizer or, on macOS,
 * DYLD_INSERT_LIBRARIES=/usr/lib/libgmalloc.dylib.
 *
 * As in declare-fetch-move-test, a view with a volatile filter makes an
 * honest server answer "move backward n" with "MOVE 0": the filter lets the
 * existing rows pass until the sequence is set past GATE_SHUT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define	NROWS		1000
#define	GATE_SHUT	1000000
#define	PAGE_ROWS	700

static SQLINTEGER	id[PAGE_ROWS];
static SQLLEN		id_ind[PAGE_ROWS];
static SQLCHAR		note[PAGE_ROWS][32];
static SQLLEN		note_ind[PAGE_ROWS];

static void
scroll_to(HSTMT hstmt, SQLLEN row)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, row);
	if (SQL_SUCCEEDED(rc))
		printf("scroll to row %d: id %d\n", (int) row, (int) id[0]);
	else
	{
		printf("scroll to row %d failed\n", (int) row);
		print_diag("", SQL_HANDLE_STMT, hstmt);
	}
	fflush(stdout);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt_cmd = SQL_NULL_HSTMT;
	char		sql[300];

	/*
	 * The rowset of the failed scroll must not be smaller than Fetch. With
	 * Protocol=7.4-1 the failed scroll would roll back the transaction and
	 * close the cursor, and no row could be added.
	 */
	test_connect_ext("UseDeclareFetch=1;Fetch=100;Protocol=7.4-2");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cmd);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	snprintf(sql, sizeof(sql),
			 "create temporary table moveadd_tbl as "
			 "select g as id, 'item ' || g as note "
			 "from generate_series(1, %d) g",
			 NROWS);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "create table failed", hstmt_cmd);
	rc = SQLExecDirect(hstmt_cmd,
					   (SQLCHAR *) "create temporary sequence moveadd_seq",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "create sequence failed", hstmt_cmd);
	/* the added row always passes, so that the driver can read it back */
	snprintf(sql, sizeof(sql),
			 "create temporary view moveadd_view as "
			 "select id, note, ctid from moveadd_tbl "
			 "where nextval('moveadd_seq') < %d or id > %d",
			 GATE_SHUT, NROWS);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "create view failed", hstmt_cmd);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, note, sizeof(note[0]), note_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "select id, note from moveadd_view",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/* leave a cache of one block of rows in the middle of the result */
	scroll_to(hstmt, 701);
	scroll_to(hstmt, 301);

	/* after this a backward scan finds no row */
	snprintf(sql, sizeof(sql), "select setval('moveadd_seq', %d)", GATE_SHUT);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "setval failed", hstmt_cmd);
	rc = SQLFreeStmt(hstmt_cmd, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt_cmd);

	/* scroll backward to a rowset larger than the cache */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) PAGE_ROWS, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	scroll_to(hstmt, 2);

	/* and add a row */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) 1, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);
	id[0] = NROWS + 1;
	id_ind[0] = sizeof(id[0]);
	strcpy((char *) note[0], "new item");
	note_ind[0] = SQL_NTS;
	rc = SQLBulkOperations(hstmt, SQL_ADD);
	CHECK_STMT_RESULT(rc, "SQLBulkOperations failed", hstmt);
	printf("row added\n");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cmd);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_cmd);

	test_disconnect();

	return 0;
}
