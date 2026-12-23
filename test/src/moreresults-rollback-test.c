/*
 * Test a rollback in a transaction that did two things. It updated a row
 * of a batch's first result with SQLSetPos. Then SQLMoreResults moved to
 * the batch's second result. Neither the rollback of a failed statement
 * nor the rollback of the whole transaction may run UndoRollback() on the
 * first result: SQLMoreResults has freed the table info that
 * UndoRollback() reads.
 */
#include <stdio.h>
#include <string.h>

#include "common.h"

static HSTMT hstmt = SQL_NULL_HSTMT;

static void
exec_ok(const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

static void
print_orders(void)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt,
		(SQLCHAR *) "SELECT id, status FROM orders ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/*
 * Update order 1 through the cursor of the batch's SELECT and move on to
 * the result of the batch's UPDATE.
 */
static void
update_order_and_move_on(HSTMT cursor, const char *new_status)
{
	SQLRETURN	rc;
	SQLINTEGER	id;
	SQLCHAR		status[32];
	SQLLEN		id_ind, status_ind;

	/* without the WHERE clause the first fetch fails with 42P02 */
	rc = SQLExecDirect(cursor, (SQLCHAR *)
		"SELECT id, status FROM orders WHERE id > 0;"
		" UPDATE report_runs SET runs = runs + 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", cursor);
	rc = SQLBindCol(cursor, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLBindCol(cursor, 2, SQL_C_CHAR, status, sizeof(status), &status_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLFetchScroll(cursor, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", cursor);

	id_ind = SQL_IGNORE;		/* serial column */
	strcpy((char *) status, new_status);
	status_ind = SQL_NTS;
	rc = SQLSetPos(cursor, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos update failed", cursor);
	printf("order %d is now %s\n", (int) id, new_status);

	rc = SQLMoreResults(cursor);
	CHECK_STMT_RESULT(rc, "SQLMoreResults failed", cursor);
	printf("on the result of the batch's UPDATE\n");
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		cursor = SQL_NULL_HSTMT;
	SQLCHAR		sqlstate[6] = "";

	/* the outcome of case 1 depends on the rollback-on-error level */
	test_connect_ext("UseDeclareFetch=0;Protocol=7.4-2");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_ok("CREATE TEMPORARY TABLE orders "
			"(id serial PRIMARY KEY, status text)");
	exec_ok("INSERT INTO orders (status) VALUES ('open'), ('open')");
	exec_ok("CREATE TEMPORARY TABLE report_runs (runs int)");
	exec_ok("INSERT INTO report_runs VALUES (0)");
	exec_ok("CREATE TEMPORARY TABLE discount_codes (code text PRIMARY KEY)");
	exec_ok("INSERT INTO discount_codes VALUES ('SUMMER')");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);

	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", cursor);

	printf("Case 1: another statement fails and is rolled back\n");
	update_order_and_move_on(cursor, "closed");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO discount_codes VALUES ('SUMMER')", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("the duplicate code was filed\n");
	else
	{
		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, NULL, NULL, 0, NULL);
		printf("the duplicate code was refused, SQLSTATE=%s\n", sqlstate);
	}
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	printf("committed\n");
	rc = SQLFreeStmt(cursor, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", cursor);
	print_orders();

	printf("Case 2: the transaction is rolled back\n");
	update_order_and_move_on(cursor, "shipped");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	printf("rolled back\n");
	rc = SQLFreeStmt(cursor, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", cursor);
	print_orders();

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	SQLFreeHandle(SQL_HANDLE_STMT, cursor);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	return 0;
}
