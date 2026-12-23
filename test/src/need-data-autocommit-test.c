/*
 * Test the other statements of a connection in autocommit mode
 * while SQLSetPos or SQLBulkOperations runs on one statement.
 * The operation turns autocommit off for a transaction of its
 * own.
 *
 * While the operation waits for data at execution, its transaction is
 * open. A write on another statement would join that transaction,
 * although the application is in autocommit mode. The write would be
 * rolled back when the operation fails. So a statement executed on
 * another statement handle fails with HY010. Once the operation is done
 * or cancelled, writes are committed again.
 *
 * Without data at execution, the operation holds the connection's lock
 * until it ends. A write that another thread makes during that time
 * waits for the lock. It is then committed in a transaction of its own,
 * even when the operation fails.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifdef WIN32
typedef HANDLE thread_t;
#define THREAD_FUNC DWORD WINAPI
typedef DWORD (WINAPI *thread_func_t)(void *);
#define THREAD_RETURN return 0
#else
#include <pthread.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#endif

#define ITERATIONS 300

static HSTMT edit = SQL_NULL_HSTMT;
static HSTMT audit = SQL_NULL_HSTMT;
static char title[64];
static SQLLEN title_ind;

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/* Insert a row into audit on the statement audit and print the outcome */
static void
write_audit(const char *what)
{
	SQLRETURN	rc;
	char		sql[128];

	snprintf(sql, sizeof(sql), "INSERT INTO audit VALUES ('%s')", what);
	rc = SQLExecDirect(audit, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("audit INSERT succeeded\n");
	else
		print_diag("audit INSERT failed", SQL_HANDLE_STMT, audit);
	SQLFreeStmt(audit, SQL_CLOSE);
}

/*
 * Roll back and print the rows of audit. The rows that the rollback
 * leaves are the committed ones. In autocommit mode every write must be
 * committed already, so the rollback must not remove a row.
 */
static void
print_committed_audit(void)
{
	SQLRETURN	rc;

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLExecDirect(audit, (SQLCHAR *)
		"SELECT what FROM audit ORDER BY what", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", audit);
	print_result(audit);
	SQLFreeStmt(audit, SQL_CLOSE);
}

static void
open_cursor(void)
{
	SQLRETURN	rc;

	SQLFreeStmt(edit, SQL_CLOSE);
	rc = SQLExecDirect(edit, (SQLCHAR *)
		"SELECT title FROM notes ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", edit);
	rc = SQLFetchScroll(edit, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", edit);
}

/*
 * Start the operation with the title sent at execution, write on the
 * other statement while it waits, then send the title.
 */
static void
write_while_waiting(const char *label, const char *tag,
					SQLSMALLINT operation, const char *new_title)
{
	SQLRETURN	rc;
	PTR			paramid;

	printf("-- %s\n", label);
	open_cursor();
	title_ind = SQL_DATA_AT_EXEC;
	if (SQL_ADD == operation)
		rc = SQLBulkOperations(edit, SQL_ADD);
	else
		rc = SQLSetPos(edit, 1, operation, SQL_LOCK_NO_CHANGE);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("the operation does not wait for data",
				   SQL_HANDLE_STMT, edit);
		exit(1);
	}
	write_audit("during");
	rc = SQLParamData(edit, &paramid);
	if (SQL_NEED_DATA == rc)
		rc = SQLPutData(edit, (PTR) new_title, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		rc = SQLParamData(edit, &paramid);
	if (SQL_SUCCEEDED(rc))
		printf("the operation succeeded\n");
	else
		print_diag("the operation failed", SQL_HANDLE_STMT, edit);
	write_audit(tag);
	print_committed_audit();
}

/* Start the operation, and cancel it while it waits for data. */
static void
write_after_cancel(void)
{
	SQLRETURN	rc;

	printf("-- SQLSetPos SQL_UPDATE, cancelled\n");
	open_cursor();
	title_ind = SQL_DATA_AT_EXEC;
	rc = SQLSetPos(edit, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("the operation does not wait for data",
				   SQL_HANDLE_STMT, edit);
		exit(1);
	}
	rc = SQLCancel(edit);
	CHECK_STMT_RESULT(rc, "SQLCancel failed", edit);
	write_audit("after 4");
	print_committed_audit();
}

/*
 * Start an operation that fails on its arguments, before it writes, and
 * write on the other statement afterwards.
 */
static void
write_after_missing_bookmark(void)
{
	SQLRETURN	rc;

	printf("-- SQLBulkOperations SQL_DELETE_BY_BOOKMARK, without a bookmark\n");
	open_cursor();
	rc = SQLBulkOperations(edit, SQL_DELETE_BY_BOOKMARK);
	if (SQL_SUCCEEDED(rc))
		printf("the operation succeeded\n");
	else
		print_diag("the operation failed", SQL_HANDLE_STMT, edit);
	write_audit("after 5");
	print_committed_audit();
}

static THREAD_FUNC
audit_writer(void *arg)
{
	SQLRETURN	rc;
	int			i, *acknowledged = (int *) arg;

	for (i = 0; i < ITERATIONS; i++)
	{
		rc = SQLExecDirect(audit, (SQLCHAR *)
			"INSERT INTO thread_audit VALUES (1)", SQL_NTS);
		if (SQL_SUCCEEDED(rc))
			(*acknowledged)++;
		SQLFreeStmt(audit, SQL_CLOSE);
	}
	THREAD_RETURN;
}

static void
start_thread(thread_t *t, thread_func_t func, void *arg)
{
#ifdef WIN32
	*t = CreateThread(NULL, 0, func, arg, 0, NULL);
	if (NULL == *t)
#else
	if (0 != pthread_create(t, NULL, func, arg))
#endif
	{
		printf("could not start a thread\n");
		exit(1);
	}
}

static void
join_thread(thread_t t)
{
#ifdef WIN32
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
#else
	pthread_join(t, NULL);
#endif
}

/*
 * Add rows that the table refuses on one thread, and write on another
 * statement on a second thread. Every write that succeeded must be
 * committed.
 */
static void
write_from_thread(void)
{
	SQLRETURN	rc;
	thread_t	writer;
	int			i, acknowledged = 0, refused = 0;
	SQLINTEGER	committed = 0;
	SQLLEN		committed_ind;

	printf("-- a write on another thread while rows are refused\n");
	exec_sql(audit, "CREATE TEMPORARY TABLE thread_audit (n int)");
	open_cursor();
	start_thread(&writer, audit_writer, &acknowledged);
	for (i = 0; i < ITERATIONS; i++)
	{
		strcpy(title, "a title that is too long");
		title_ind = SQL_NTS;
		rc = SQLBulkOperations(edit, SQL_ADD);
		if (!SQL_SUCCEEDED(rc))
			refused++;
	}
	join_thread(writer);
	printf("refused adds: %d of %d\n", refused, ITERATIONS);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLExecDirect(audit, (SQLCHAR *)
		"SELECT count(*) FROM thread_audit", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", audit);
	rc = SQLFetch(audit);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", audit);
	rc = SQLGetData(audit, 1, SQL_C_SLONG, &committed, 0, &committed_ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", audit);
	SQLFreeStmt(audit, SQL_CLOSE);
	printf("acknowledged writes committed: %s\n",
		   committed == acknowledged && acknowledged == ITERATIONS ?
		   "all" : "not all");
	if (committed != acknowledged)
		printf("%d acknowledged, %d committed\n",
			   acknowledged, (int) committed);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &edit);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &audit);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_sql(audit, "CREATE TEMPORARY TABLE notes "
			 "(id serial PRIMARY KEY, title varchar(10))");
	exec_sql(audit, "INSERT INTO notes (title) VALUES ('old')");
	exec_sql(audit, "CREATE TEMPORARY TABLE audit (what text)");

	rc = SQLSetStmtAttr(edit, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", edit);
	rc = SQLSetStmtAttr(edit, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", edit);
	rc = SQLBindCol(edit, 1, SQL_C_CHAR, title, sizeof(title), &title_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", edit);

	write_while_waiting("SQLSetPos SQL_UPDATE, the value fits",
						"after 1", SQL_UPDATE, "new title");
	write_while_waiting("SQLSetPos SQL_UPDATE, the value is too long",
						"after 2", SQL_UPDATE, "a title that is too long");
	write_while_waiting("SQLBulkOperations SQL_ADD, the value is too long",
						"after 3", SQL_ADD, "a title that is too long");

	write_after_cancel();
	write_after_missing_bookmark();
	write_from_thread();

	SQLFreeHandle(SQL_HANDLE_STMT, edit);
	SQLFreeHandle(SQL_HANDLE_STMT, audit);
	test_disconnect();

	return 0;
}
