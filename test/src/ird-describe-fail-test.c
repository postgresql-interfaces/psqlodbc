/*
 * Read a field of the IRD of a prepared statement that the server cannot
 * describe.
 *
 * SQLGetDescField and SQLGetDescRec on an IRD may describe the statement
 * on the server as SQLColAttribute does, and must end the call on the
 * statement as SQLColAttribute does. Otherwise the connection stays locked
 * for the describe, so every other thread using the connection waits, and
 * the failed describe is not rolled back, so the transaction stays aborted.
 *
 * A call that has not returned after TIMEOUT seconds fails the test.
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
#include <unistd.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#endif

#define TIMEOUT 10

static HSTMT hstmt = SQL_NULL_HSTMT;
static HSTMT hother = SQL_NULL_HSTMT;
static volatile int finished;
static SQLRETURN thread_rc;

/* run func on another thread; returns FALSE if it does not come back */
static BOOL
run_on_thread(thread_func_t func, void *arg)
{
	thread_t	t;
#ifndef WIN32
	int			i;
#endif

	finished = 0;
#ifdef WIN32
	t = CreateThread(NULL, 0, func, arg, 0, NULL);
	if (NULL == t)
#else
	if (0 != pthread_create(&t, NULL, func, arg))
#endif
	{
		printf("could not start a thread\n");
		exit(1);
	}
#ifdef WIN32
	if (WAIT_OBJECT_0 != WaitForSingleObject(t, TIMEOUT * 1000))
		return FALSE;
	CloseHandle(t);
#else
	for (i = 0; i < TIMEOUT * 100 && !finished; i++)
		usleep(10000);
	if (!finished)
		return FALSE;
	pthread_join(t, NULL);
#endif
	return TRUE;
}

/* an unrelated query on another statement of the connection */
static THREAD_FUNC
other_statement(void *arg)
{
	thread_rc = SQLExecDirect(hother, (SQLCHAR *) "SELECT 1", SQL_NTS);
	if (SQL_SUCCEEDED(thread_rc))
		SQLFreeStmt(hother, SQL_CLOSE);
	finished = 1;
	THREAD_RETURN;
}

/* the connection and its transaction must be as they were before the read */
static void
check_connection(const char *what)
{
	SQLRETURN	rc;

	if (!run_on_thread(other_statement, NULL))
	{
		printf("%s: another thread is blocked on the connection\n", what);
		exit(1);
	}
	CHECK_STMT_RESULT(thread_rc, "SQLExecDirect on another thread failed",
					  hother);
	printf("%s: another thread used the connection\n", what);

	rc = SQLExecDirect(hother, (SQLCHAR *) "SELECT 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hother);
	rc = SQLFreeStmt(hother, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);
	printf("%s: the transaction is usable\n", what);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	SQLHDESC	ird;
	SQLSMALLINT	cols, type;
	SQLCHAR		name[64];
	SQLSMALLINT	namelen;

	setvbuf(stdout, NULL, _IONBF, 0);

	/* statement-level rollback, whatever the suite's options are */
	test_connect_ext("Protocol=7.4-2");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "failed to turn autocommit off", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hother);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* be in a transaction */
	rc = SQLExecDirect(hother, (SQLCHAR *) "SELECT 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hother);
	rc = SQLFreeStmt(hother, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);

	rc = SQLPrepare(hstmt, (SQLCHAR *)
					"SELECT id, t FROM no_such_table WHERE id = ?", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);

	/* the first describe fails inside a statement call */
	rc = SQLNumResultCols(hstmt, &cols);
	if (SQL_SUCCEEDED(rc))
	{
		printf("SQLNumResultCols succeeded on a table that does not exist\n");
		exit(1);
	}
	check_connection("SQLNumResultCols");

	/* then through the descriptor */
	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_IMP_ROW_DESC, &ird, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);

	rc = SQLGetDescField(ird, 1, SQL_DESC_TYPE, &type, 0, NULL);
	if (SQL_SUCCEEDED(rc))
	{
		printf("SQLGetDescField succeeded on a table that does not exist\n");
		exit(1);
	}
	check_connection("SQLGetDescField");

	rc = SQLGetDescRec(ird, 1, name, sizeof(name), &namelen, &type, NULL,
					   NULL, NULL, NULL, NULL);
	if (SQL_SUCCEEDED(rc))
	{
		printf("SQLGetDescRec succeeded on a table that does not exist\n");
		exit(1);
	}
	check_connection("SQLGetDescRec");

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hother);

	test_disconnect();

	return 0;
}
