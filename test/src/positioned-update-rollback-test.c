/*
 * The rows written with SQLSetPos() belong to the application's transaction,
 * whether the driver sends the UPDATE or INSERT as a prepared statement or
 * with the parameters in the query text (UseServerSidePrepare=0).
 *
 * A transfer written with one SQLSetPos(SQL_UPDATE) over two rows succeeds
 * or fails as a whole: when the debit of the second row fails its CHECK,
 * the credit of the first row is undone too, by SQLEndTran(SQL_ROLLBACK)
 * in manual-commit mode and by the driver itself in autocommit mode. A row
 * added with SQLSetPos(SQL_ADD) is gone after SQLEndTran(SQL_ROLLBACK) as
 * well.
 */
#include <stdio.h>

#include "common.h"

/*
 * account 2 holds 100, so the debit fails, after the credit to account 1
 * is written
 */
#define AMOUNT		500

static HSTMT hstmt = SQL_NULL_HSTMT;
static SQLINTEGER id[2], balance[2];
static SQLLEN id_ind[2], balance_ind[2];

static void
exec_ok(const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

static void
end_tran(SQLSMALLINT completion)
{
	SQLRETURN	rc;

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, completion);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
}

static void
set_autocommit(SQLULEN autocommit)
{
	SQLRETURN	rc;

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER) autocommit,
						   SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
}

static void
print_balances(const char *when)
{
	SQLRETURN	rc;
	SQLINTEGER	value;
	SQLLEN		ind;

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT balance FROM posupd_accounts ORDER BY id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	printf("  balances %s:", when);
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
		printf(" %d", (int) value);
	printf("\n");
	SQLFreeStmt(hstmt, SQL_UNBIND);
	SQLFreeStmt(hstmt, SQL_CLOSE);
	end_tran(SQL_COMMIT);
}

/* two accounts of 100 each, and an updatable cursor with both in its rowset */
static HSTMT
open_cursor_on_accounts(void)
{
	SQLRETURN	rc;
	HSTMT		cursor = SQL_NULL_HSTMT;

	exec_ok("TRUNCATE posupd_accounts");
	exec_ok("INSERT INTO posupd_accounts VALUES (1, 100), (2, 100)");
	print_balances("before");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) 2, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLExecDirect(cursor, (SQLCHAR *)
					   "SELECT id, balance FROM posupd_accounts ORDER BY id",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", cursor);
	rc = SQLBindCol(cursor, 1, SQL_C_LONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLBindCol(cursor, 2, SQL_C_LONG, balance, 0, balance_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLFetchScroll(cursor, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", cursor);

	return cursor;
}

static void
transfer_from_account_2_to_account_1(BOOL manual_commit)
{
	SQLRETURN	rc;
	HSTMT		cursor = open_cursor_on_accounts();

	/*
	 * ends the transaction of the SELECT; the rowset stays usable
	 * (SQL_CB_PRESERVE)
	 */
	if (manual_commit)
		end_tran(SQL_COMMIT);

	balance[0] += AMOUNT;
	balance[1] -= AMOUNT;
	rc = SQLSetPos(cursor, 0, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
	{
		printf("  transfer of %d done\n", AMOUNT);
		if (manual_commit)
			end_tran(SQL_COMMIT);
	}
	else
	{
		printf("  transfer of %d refused\n", AMOUNT);
		if (manual_commit)
			end_tran(SQL_ROLLBACK);
	}
	SQLFreeHandle(SQL_HANDLE_STMT, cursor);

	print_balances("after");
}

static void
add_account_3_and_roll_back(void)
{
	SQLRETURN	rc;
	HSTMT		cursor = open_cursor_on_accounts();

	end_tran(SQL_COMMIT);

	id[0] = 3;
	balance[0] = 50;
	rc = SQLSetPos(cursor, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos(SQL_ADD) failed", cursor);
	printf("  account 3 added, rolling back\n");
	end_tran(SQL_ROLLBACK);
	SQLFreeHandle(SQL_HANDLE_STMT, cursor);

	print_balances("after");
}

static void
run_test(void)
{
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_ok("CREATE TEMPORARY TABLE posupd_accounts "
			"(id int4 PRIMARY KEY, balance int4 CHECK (balance >= 0))");

	printf("Case 1: manual commit, the application rolls back\n");
	set_autocommit(SQL_AUTOCOMMIT_OFF);
	transfer_from_account_2_to_account_1(TRUE);

	printf("Case 2: autocommit\n");
	set_autocommit(SQL_AUTOCOMMIT_ON);
	transfer_from_account_2_to_account_1(FALSE);

	printf("Case 3: manual commit, the application rolls back an added row\n");
	set_autocommit(SQL_AUTOCOMMIT_OFF);
	add_account_3_and_roll_back();

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	printf("Testing with UseServerSidePrepare=1\n");
	test_connect_ext("UseServerSidePrepare=1");
	run_test();
	test_disconnect();

	printf("Testing with UseServerSidePrepare=0\n");
	test_connect_ext("UseServerSidePrepare=0");
	run_test();
	test_disconnect();

	return 0;
}
