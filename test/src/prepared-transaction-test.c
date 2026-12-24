/*
 * Test transaction commands that the application sends with
 * SQLPrepare/SQLExecute. The driver must follow them as it follows the
 * ones sent with SQLExecDirect: ROLLBACK TO SAVEPOINT restores the keys
 * of a keyset-driven cursor, the driver's own savepoint doesn't release
 * the application's one, COMMIT ends the transaction and BEGIN starts a
 * transaction that only the application ends.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
exec_direct(HSTMT hstmt, const char *sql)
{
	int			rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
}

/*
 * The handle is not closed after SQLExecute, so the statement that
 * follows on another handle is the first one to see what the prepared
 * command did to the transaction.
 */
static void
exec_prepared(HSTMT hstmt, const char *sql)
{
	int			rc;

	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	printf("prepared: %s\n", sql);
}

static void
print_table(HSTMT hstmt)
{
	int			rc;

	exec_direct(hstmt, "select id, t from preptrans order by id");
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	int			rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	HSTMT		hprep = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	SQLCHAR		t[20];
	SQLLEN		ind, tind;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hprep);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_direct(hstmt2, "create temporary table preptrans (id int primary key, t varchar(20))");
	exec_direct(hstmt2, "insert into preptrans values (1, 'one'), (2, 'two')");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);

	/*
	 * A positioned update that is undone with a prepared ROLLBACK TO
	 * SAVEPOINT. The next positioned update must find the row again.
	 */
	printf("\n-- ROLLBACK TO SAVEPOINT after a positioned update\n");
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY, (SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, t, sizeof(t), &tind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	exec_direct(hstmt, "select id, t from preptrans order by id");
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	exec_direct(hstmt2, "savepoint before_update");
	strcpy((char *) t, "first try");
	tind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos update failed", hstmt);
	printf("updated id=%d\n", id);
	exec_prepared(hprep, "rollback to before_update");
	strcpy((char *) t, "second try");
	tind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos update after the rollback failed", hstmt);
	printf("updated id=%d again\n", id);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	print_table(hstmt2);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	/*
	 * A prepared SAVEPOINT that is set after the driver's own savepoint.
	 * The statements that follow must not release it.
	 */
	printf("\n-- SAVEPOINT followed by other statements\n");
	exec_direct(hstmt2, "insert into preptrans values (3, 'three')");
	exec_direct(hstmt2, "insert into preptrans values (4, 'four')");
	exec_prepared(hprep, "savepoint before_insert");
	exec_direct(hstmt2, "insert into preptrans values (5, 'five')");
	exec_direct(hstmt2, "insert into preptrans values (6, 'six')");
	exec_prepared(hprep, "rollback to before_insert");
	print_table(hstmt2);

	/*
	 * A prepared COMMIT. What follows belongs to a new transaction and
	 * is undone by SQLEndTran.
	 */
	printf("\n-- COMMIT followed by SQLEndTran(SQL_ROLLBACK)\n");
	exec_prepared(hprep, "commit");
	exec_direct(hstmt2, "insert into preptrans values (7, 'seven')");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	print_table(hstmt2);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	/*
	 * A prepared BEGIN in autocommit mode. The driver must not commit
	 * each statement of the transaction when it completes.
	 */
	printf("\n-- BEGIN and ROLLBACK in autocommit mode\n");
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);
	exec_prepared(hprep, "begin");
	print_table(hstmt2);
	exec_direct(hstmt2, "insert into preptrans values (8, 'eight')");
	exec_prepared(hprep, "rollback");
	print_table(hstmt2);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hprep);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hprep);

	/* Clean up */
	test_disconnect();

	return 0;
}
