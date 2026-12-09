/*
 * Test that SQL_ATTR_QUERY_TIMEOUT applies to the queries the driver runs
 * for the catalog functions.
 *
 * SQLColumns, SQLStatistics and the column lookup for an updatable cursor
 * run their queries on a statement of the driver's own. That statement
 * must get the timeout of the application's statement. Without it the
 * query runs with no timeout at all, and the driver sets the session's
 * statement_timeout to 0 for it.
 *
 * The query of SQLColumns deparses the column defaults with pg_get_expr(),
 * which waits for a lock on the table. Another connection holds an ACCESS
 * EXCLUSIVE lock here, so each call below waits until its timeout ends it.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_and_close(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * Print whether a call that had to wait for the lock was ended by the
 * timeout. The catalog functions report a failed query of theirs as HY000,
 * whatever SQLSTATE the server gave.
 */
static void
print_outcome(HSTMT hstmt, const char *label, SQLRETURN rc)
{
	char		sqlstate[32];
	char		message[1000];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;

	printf("%s: ", label);
	if (SQL_SUCCEEDED(rc))
		printf("not cancelled\n");
	else
	{
		rc = SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, &nativeerror,
						   message, sizeof(message), &textlen);
		if (SQL_SUCCEEDED(rc))
			printf("cancelled with SQLSTATE %s\n", sqlstate);
		else
			printf("failed, no error information\n");
	}
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	SQLCHAR		dsn[1024];
	int			rows;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	exec_and_close(hstmt, "DROP TABLE IF EXISTS catalog_timeout_tab");
	exec_and_close(hstmt, "CREATE TABLE catalog_timeout_tab "
				   "(id int4 PRIMARY KEY, t text DEFAULT 'foo')");

	/* A second connection, which locks the table. */
	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "failed to allocate second connection", conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "second SQLDriverConnect failed", conn2);
	rc = SQLSetConnectAttr(conn2, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);

	/*
	 * Should a call wait for the lock without a timeout after all, have the
	 * server end the locking session, so that the test fails and does not
	 * hang.
	 */
	exec_and_close(hstmt2,
				   "SET idle_in_transaction_session_timeout = '20s'");
	exec_and_close(hstmt2, "LOCK TABLE catalog_timeout_tab"
				   " IN ACCESS EXCLUSIVE MODE");

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER) 1,
						SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	printf("-- timeout 1s, the table is locked\n");
	rc = SQLColumns(hstmt, NULL, 0,
					(SQLCHAR *) "public", SQL_NTS,
					(SQLCHAR *) "catalog_timeout_tab", SQL_NTS,
					NULL, 0);
	print_outcome(hstmt, "SQLColumns", rc);

	/* SQLStatistics gets the column names from a SQLColumns of its own */
	rc = SQLStatistics(hstmt, NULL, 0,
					   (SQLCHAR *) "public", SQL_NTS,
					   (SQLCHAR *) "catalog_timeout_tab", SQL_NTS,
					   SQL_INDEX_ALL, SQL_QUICK);
	print_outcome(hstmt, "SQLStatistics", rc);

	/*
	 * An updatable cursor looks the columns of its table up before the
	 * query is sent.
	 */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt,
					   (SQLCHAR *) "SELECT * FROM catalog_timeout_tab",
					   SQL_NTS);
	print_outcome(hstmt, "SELECT with an updatable cursor", rc);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_FORWARD_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_READ_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	/* Release the lock. The same call on the same handle then succeeds. */
	rc = SQLEndTran(SQL_HANDLE_DBC, conn2, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn2);

	printf("-- timeout 1s, the table is not locked\n");
	rc = SQLColumns(hstmt, NULL, 0,
					(SQLCHAR *) "public", SQL_NTS,
					(SQLCHAR *) "catalog_timeout_tab", SQL_NTS,
					NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLColumns failed", hstmt);
	for (rows = 0; SQL_SUCCEEDED(SQLFetch(hstmt)); rows++)
		;
	printf("SQLColumns: %d rows\n", rows);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Clean up */
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	rc = SQLDisconnect(conn2);
	CHECK_CONN_RESULT(rc, "SQLDisconnect failed", conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER) 0,
						SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	exec_and_close(hstmt, "DROP TABLE catalog_timeout_tab");

	test_disconnect();

	return 0;
}
