/*
 * Test SQL_ATTR_QUERY_TIMEOUT on the queries the driver sends for a
 * statement outside its execution: the later FETCHes of a declare/fetch
 * cursor, the DELETE of SQLSetPos, and the Parse that SQLNumResultCols
 * sends before the statement is executed.
 *
 * The driver implements the timeout with "SET statement_timeout", a
 * setting of the session, and every executed statement leaves its own
 * value there. A statement executed on another handle in the meantime
 * must not change the timeout those queries run under.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
print_sqlstate(const char *what, HSTMT hstmt)
{
	char		sqlstate[32];
	char		message[1000];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;

	if (SQL_SUCCEEDED(SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate,
									&nativeerror, message, sizeof(message),
									&textlen)))
		printf("%s cancelled with SQLSTATE %s\n", what, sqlstate);
	else
		printf("%s failed, no error information\n", what);
}

static HSTMT
alloc_stmt(SQLULEN timeout)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER) timeout,
						SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	return hstmt;
}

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
 * Read 30 rows through a cursor of 10 rows per FETCH. Row 25, in the third
 * block, takes "seconds" to compute. Between executing and fetching,
 * another handle with another timeout executes a statement.
 */
static void
fetch_slow_block(const char *label, SQLULEN cursor_timeout,
				 SQLULEN other_timeout, int seconds)
{
	SQLRETURN	rc;
	HSTMT		hstmt_cursor = alloc_stmt(cursor_timeout);
	HSTMT		hstmt_other = alloc_stmt(other_timeout);
	char		sql[200];
	int			rows = 0;

	snprintf(sql, sizeof(sql),
			 "SELECT g, pg_sleep(CASE WHEN g = 25 THEN %d ELSE 0 END)::text"
			 " FROM generate_series(1, 30) g", seconds);
	rc = SQLExecDirect(hstmt_cursor, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt_cursor);

	exec_and_close(hstmt_other, "SELECT 1");

	while (SQL_SUCCEEDED(rc = SQLFetch(hstmt_cursor)))
		rows++;
	printf("%s: %d rows fetched, ", label, rows);
	if (rc == SQL_NO_DATA)
		printf("fetch not cancelled\n");
	else
		print_sqlstate("fetch", hstmt_cursor);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cursor);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_cursor);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_other);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_other);
}

/*
 * Delete a row whose DELETE takes 3 seconds through a cursor with a
 * timeout of 1 second, after a statement on a handle without a timeout.
 */
static void
delete_slow_row(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt_cursor = alloc_stmt(1);
	HSTMT		hstmt_other = alloc_stmt(0);

	exec_and_close(hstmt_other,
				   "CREATE TEMPORARY TABLE timeout_jobs "
				   "(id int4 PRIMARY KEY, payload text)");
	exec_and_close(hstmt_other,
				   "INSERT INTO timeout_jobs VALUES (1, 'job 1')");
	exec_and_close(hstmt_other,
				   "CREATE FUNCTION pg_temp.timeout_jobs_slow_delete() "
				   "RETURNS trigger LANGUAGE plpgsql AS "
				   "'BEGIN PERFORM pg_sleep(3); RETURN OLD; END'");
	exec_and_close(hstmt_other,
				   "CREATE TRIGGER slow_delete BEFORE DELETE ON timeout_jobs "
				   "FOR EACH ROW "
				   "EXECUTE PROCEDURE pg_temp.timeout_jobs_slow_delete()");

	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt_cursor);
	rc = SQLSetStmtAttr(hstmt_cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt_cursor);
	rc = SQLExecDirect(hstmt_cursor, (SQLCHAR *)
					   "SELECT id, payload FROM timeout_jobs WHERE id = 1",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt_cursor);
	rc = SQLFetchScroll(hstmt_cursor, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt_cursor);

	exec_and_close(hstmt_other, "SELECT 1");

	printf("timeout 1 after a statement without timeout: ");
	rc = SQLSetPos(hstmt_cursor, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("SQLSetPos(SQL_DELETE) not cancelled\n");
	else
		print_sqlstate("SQLSetPos(SQL_DELETE)", hstmt_cursor);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_cursor);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_cursor);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_other);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_other);
}

/*
 * Describe a prepared statement on a table that another connection has
 * locked, through a statement with a timeout of 1 second, after a
 * statement without a timeout. The session waits 5 seconds for the lock,
 * so the Parse must end with the timeout and not with the lock timeout.
 */
static void
parse_locked_table(void)
{
	SQLRETURN	rc;
	SQLHDBC		conn2;
	HSTMT		hstmt_lock;
	HSTMT		hstmt_prepared;
	HSTMT		hstmt_other;
	SQLCHAR		dsn[1024];
	SQLSMALLINT	cols;

	/* the driver describes with a Parse on the server */
	test_connect_ext("UseServerSidePrepare=1;UseDeclareFetch=0");
	hstmt_prepared = alloc_stmt(1);
	hstmt_other = alloc_stmt(0);
	exec_and_close(hstmt_other, "DROP TABLE IF EXISTS timeout_locked");
	exec_and_close(hstmt_other, "CREATE TABLE timeout_locked (id int4)");

	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", conn2);
	rc = SQLSetConnectAttr(conn2, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt_lock);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);
	rc = SQLExecDirect(hstmt_lock, (SQLCHAR *)
					   "LOCK TABLE timeout_locked IN ACCESS EXCLUSIVE MODE",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "LOCK TABLE failed", hstmt_lock);

	exec_and_close(hstmt_other, "SET lock_timeout = '5s'");
	rc = SQLPrepare(hstmt_prepared, (SQLCHAR *)
					"SELECT id FROM timeout_locked", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt_prepared);
	printf("timeout 1 after a statement without timeout: ");
	rc = SQLNumResultCols(hstmt_prepared, &cols);
	if (SQL_SUCCEEDED(rc))
		printf("SQLNumResultCols not cancelled\n");
	else
		print_sqlstate("SQLNumResultCols", hstmt_prepared);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn2, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_lock);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_prepared);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_prepared);
	exec_and_close(hstmt_other, "DROP TABLE timeout_locked");
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt_other);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt_other);
	test_disconnect();
}

int main(int argc, char **argv)
{
	printf("-- later FETCH of a declare/fetch cursor\n");
	test_connect_ext("UseDeclareFetch=1;Fetch=10");
	fetch_slow_block("no timeout after a statement with timeout 1", 0, 1, 2);
	fetch_slow_block("timeout 1 after a statement without timeout", 1, 0, 3);
	test_disconnect();

	printf("-- DELETE of SQLSetPos\n");
	test_connect();
	delete_slow_row();
	test_disconnect();

	printf("-- Parse before the execution\n");
	parse_locked_table();

	return 0;
}
