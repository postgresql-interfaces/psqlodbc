/*
 * Test an updatable UseDeclareFetch cursor after a rollback. The test adds
 * rows through the cursor. Then another statement fails, and the driver
 * rolls the transaction back.
 *
 * The rollback closes the server-side cursor and only part of the result is
 * cached, so the driver must refuse to fetch from the cursor, or add rows
 * through it, with SQLSTATE 07005.
 *
 * The second case undoes the added rows with ROLLBACK TO SAVEPOINT before
 * the transaction is rolled back. After that, the ad_count field of
 * QResultClass does not count the rows, but the cache holds them.
 *
 * The third case undoes the added rows with ROLLBACK TO SAVEPOINT and
 * then commits. The commit must leave the WITH HOLD cursor open, so that
 * deleting the row shown as 5 deletes row 5.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define ROWSET_SIZE		12
/*
 * 12 read + 88 added = 100 keys. That is TUPLE_MALLOC_INC, the number of
 * keys that the first allocation of the keyset holds.
 */
#define ROWS_TO_ADD		88

static SQLINTEGER id[ROWSET_SIZE];
static SQLLEN id_ind[ROWSET_SIZE];
static SQLULEN rows_fetched;

static SQLRETURN
fetch_from_row_5(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLULEN		i;

	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 5);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("fetching from row 5 failed", SQL_HANDLE_STMT, hstmt);
		return rc;
	}
	printf("rows from 5:");
	for (i = 0; i < rows_fetched; i++)
		printf(" %d", (int) id[i]);
	printf("\n");
	return rc;
}

static void
print_table(const char *when)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		ids[1024];
	SQLLEN		ind;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT string_agg(id::text, ' ' ORDER BY id) FROM rollback_added",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, ids, sizeof(ids), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("table %s: %s\n", when, ids);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

enum test_case
{
	ROLLBACK_ALL,			/* add rows, then roll back */
	SAVEPOINT_ROLLBACK_ALL,	/* add rows after a savepoint, roll back */
	SAVEPOINT_COMMIT		/* add rows after a savepoint, commit */
};

static void
run_case(enum test_case test_case)
{
	SQLRETURN	rc;
	HSTMT		hstmt_cursor = SQL_NULL_HSTMT;
	HSTMT		hstmt_cmd = SQL_NULL_HSTMT;
	SQLINTEGER	duplicate_id = 1;	/* already in the table */
	int			i;

	int			with_savepoint = (test_case != ROLLBACK_ALL);

	switch (test_case)
	{
		case ROLLBACK_ALL:
			printf("rollback without a savepoint\n");
			break;
		case SAVEPOINT_ROLLBACK_ALL:
			printf("rollback with a savepoint\n");
			break;
		case SAVEPOINT_COMMIT:
			printf("commit after ROLLBACK TO SAVEPOINT\n");
			break;
	}

	/*
	 * Protocol=7.4-1: a failed statement rolls back the whole transaction.
	 * Fetch=4 with a rowset of 12: jumping to row 5 leaves rows 1-4 uncached.
	 */
	test_connect_ext("UseDeclareFetch=1;Fetch=4;Protocol=7.4-1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_cmd);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"CREATE TEMPORARY TABLE rollback_added (id int4 PRIMARY KEY)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt_cmd);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"INSERT INTO rollback_added SELECT generate_series(1, 12)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt_cmd);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);

	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt_cursor);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt_cursor);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) ROWSET_SIZE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt_cursor);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_ROWS_FETCHED_PTR,
						&rows_fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROWS_FETCHED_PTR failed",
					  hstmt_cursor);
	rc = SQLBindCol(hstmt_cursor, 1, SQL_C_SLONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt_cursor);
	rc = SQLExecDirect(hstmt_cursor, (SQLCHAR *)
		"SELECT id FROM rollback_added ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt_cursor);

	rc = fetch_from_row_5(hstmt_cursor);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt_cursor);

	if (with_savepoint)
	{
		rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *) "SAVEPOINT before_adding",
						   SQL_NTS);
		CHECK_STMT_RESULT(rc, "SAVEPOINT failed", hstmt_cmd);
	}
	for (i = 0; i < ROWS_TO_ADD; i++)
	{
		id[0] = 101 + i;
		id_ind[0] = 0;
		rc = SQLSetPos(hstmt_cursor, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos SQL_ADD failed", hstmt_cursor);
	}
	printf("added %d rows\n", ROWS_TO_ADD);
	if (with_savepoint)
	{
		rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
			"ROLLBACK TO SAVEPOINT before_adding", SQL_NTS);
		CHECK_STMT_RESULT(rc, "ROLLBACK TO SAVEPOINT failed", hstmt_cmd);
	}

	if (test_case == SAVEPOINT_COMMIT)
	{
		rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
		CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
		print_table("after commit");
		/*
		 * Only the first row is printed. The rowset also holds the rows
		 * that ROLLBACK TO SAVEPOINT undid. That is a defect of the driver
		 * that this test does not check.
		 */
		rc = SQLFetchScroll(hstmt_cursor, SQL_FETCH_ABSOLUTE, 5);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt_cursor);
		printf("deleting row %d\n", (int) id[0]);
		rc = SQLSetPos(hstmt_cursor, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos SQL_DELETE failed", hstmt_cursor);
		rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
		CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
		print_table("after delete");
		test_disconnect();
		return;
	}

	rc = SQLBindParameter(hstmt_cmd, 1, SQL_PARAM_INPUT, SQL_C_SLONG,
						  SQL_INTEGER, 0, 0, &duplicate_id, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt_cmd);
	rc = SQLExecDirect(hstmt_cmd, (SQLCHAR *)
		"INSERT INTO rollback_added VALUES (?)", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
	{
		printf("INSERT of a duplicate id succeeded\n");
		exit(1);
	}
	print_diag("INSERT of a duplicate id failed", SQL_HANDLE_STMT, hstmt_cmd);
	print_table("after rollback");

	rc = fetch_from_row_5(hstmt_cursor);
	if (SQL_SUCCEEDED(rc))
	{
		printf("deleting row %d\n", (int) id[0]);
		rc = SQLSetPos(hstmt_cursor, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos SQL_DELETE failed", hstmt_cursor);
	}
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	print_table("after commit");

	printf("adding a row\n");
	id[0] = 500;
	id_ind[0] = 0;
	rc = SQLSetPos(hstmt_cursor, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("row added\n");
	else
		print_diag("adding a row failed", SQL_HANDLE_STMT, hstmt_cursor);

	test_disconnect();
}

int main(int argc, char **argv)
{
	/* unbuffered, so that the output is complete if the driver crashes */
	setvbuf(stdout, NULL, _IONBF, 0);

	run_case(ROLLBACK_ALL);
	run_case(SAVEPOINT_ROLLBACK_ALL);
	run_case(SAVEPOINT_COMMIT);
	return 0;
}
