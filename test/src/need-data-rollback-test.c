/*
 * Run other statements on the connection while an execution waits for
 * data-at-execution parameters.
 *
 * A call that returns SQL_NEED_DATA ends its rollback point and releases
 * the connection lock, although the execution goes on when the data
 * arrives. Otherwise a statement that fails on another handle rolls back
 * to the waiting execution's savepoint, and the rows already inserted are
 * gone while the insert and the commit report success; and another thread
 * that uses the connection waits until the upload ends.
 *
 * A thread that has not finished after TIMEOUT seconds fails the test.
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
#define ROWS	3

/*
 * The statements to fail with before the data of each row arrives: one the
 * driver rejects before it sends anything, after the first row, which may
 * have opened the transaction without a savepoint, and one that fails in
 * the server, after a row that had a savepoint set in front of it.
 */
static char *failing[ROWS] = {
	NULL,
	"SELECT {fn concat(",
	"SELECT CAST('x' AS integer)"
};

static HSTMT hupload = SQL_NULL_HSTMT;
static SQLLEN upload_ind = SQL_DATA_AT_EXEC;
static volatile int finished;

/* run func on another thread and wait for it, at most TIMEOUT seconds */
static void
run_in_thread(thread_func_t func, void *arg)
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
	{
		printf("thread did not finish\n");
		exit(1);
	}
	CloseHandle(t);
#else
	for (i = 0; i < TIMEOUT * 100 && !finished; i++)
		usleep(10000);
	if (!finished)
	{
		printf("thread did not finish\n");
		exit(1);
	}
	pthread_join(t, NULL);
#endif
}

/* start an upload on a new statement handle, and leave it waiting */
static THREAD_FUNC
start_upload(void *arg)
{
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hupload);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLBindParameter(hupload, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 1, 0,
						  &upload_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hupload);
	rc = SQLExecDirect(hupload, (SQLCHAR *) "INSERT INTO uploads VALUES (?)",
					   SQL_NTS);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLExecDirect did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hupload);
		exit(1);
	}
	printf("upload started on one thread\n");
	finished = 1;
	THREAD_RETURN;
}

/* send the data of the upload and finish it */
static THREAD_FUNC
finish_upload(void *arg)
{
	SQLRETURN	rc;
	PTR			token = NULL;

	rc = SQLParamData(hupload, &token);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLParamData did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hupload);
		exit(1);
	}
	rc = SQLPutData(hupload, "abc", 3);
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hupload);
	rc = SQLParamData(hupload, &token);
	CHECK_STMT_RESULT(rc, "SQLParamData failed", hupload);
	printf("upload finished on another thread\n");
	finished = 1;
	THREAD_RETURN;
}

static void
exec_or_exit(HSTMT hstmt, char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hother = SQL_NULL_HSTMT;
	HSTMT		hlo = SQL_NULL_HSTMT;
	SQLINTEGER	ids[ROWS];
	SQLLEN		body_ind[ROWS];
	SQLUSMALLINT status[ROWS];
	SQLLEN		lo_ind = SQL_DATA_AT_EXEC;
	char		body[16];
	PTR			token = NULL;
	int			row;

	/*
	 * Roll back the failing statement only, and execute the rows of a
	 * parameter array one at a time.
	 */
	test_connect_ext("Protocol=7.4-2;BatchSize=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hother);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_or_exit(hother, "CREATE TEMPORARY TABLE notes(id int4, body text)");
	exec_or_exit(hother, "CREATE TEMPORARY TABLE uploads(data bytea)");
	exec_or_exit(hother, "CREATE TEMPORARY TABLE lo_uploads(data lo)");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	/*
	 * A parameter array whose rows are inserted one at a time, with a
	 * statement that fails on another handle in between.
	 */
	for (row = 0; row < ROWS; row++)
	{
		ids[row] = row + 1;
		body_ind[row] = SQL_DATA_AT_EXEC;
		status[row] = 999;
	}
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER) ROWS, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAM_STATUS_PTR, status, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
						  0, 0, ids, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR,
						  SQL_LONGVARCHAR, 0, 0, (SQLPOINTER) 2, 0, body_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "INSERT INTO notes VALUES (?, ?)",
					   SQL_NTS);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLExecDirect did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
	/* SQLParamData executes the previous row before it asks for the next */
	for (row = 0; SQL_NEED_DATA == (rc = SQLParamData(hstmt, &token)); row++)
	{
		if (failing[row])
		{
			/* the rows before this one are inserted */
			rc = SQLExecDirect(hother, (SQLCHAR *) failing[row], SQL_NTS);
			if (SQL_SUCCEEDED(rc))
			{
				printf("the other statement succeeded unexpectedly\n");
				exit(1);
			}
			printf("another statement failed before the data of row %d "
				   "arrived\n", row + 1);
		}
		snprintf(body, sizeof(body), "note %d", row + 1);
		rc = SQLPutData(hstmt, body, SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
	}
	CHECK_STMT_RESULT(rc, "SQLParamData failed", hstmt);
	for (row = 0; row < ROWS; row++)
		printf("row %d: %s\n", row + 1,
			   SQL_PARAM_SUCCESS == status[row] ? "SQL_PARAM_SUCCESS" :
			   "not inserted");

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	/* all the rows reported as inserted must be there */
	rc = SQLExecDirect(hother, (SQLCHAR *)
					   "SELECT id, body FROM notes ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hother);
	print_result(hother);
	rc = SQLFreeStmt(hother, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);

	/*
	 * In a transaction, a large object upload that the server refuses
	 * must leave the transaction usable. The role pg_monitor may not call
	 * lo_creat() once PUBLIC may not. The transaction is rolled back at
	 * the end, which undoes the REVOKE. The REVOKE needs a superuser.
	 */
	exec_or_exit(hother, "INSERT INTO notes VALUES (4, 'note 4')");
	exec_or_exit(hother, "REVOKE EXECUTE ON FUNCTION pg_catalog.lo_creat(int) "
				 "FROM PUBLIC");
	exec_or_exit(hother, "SET LOCAL ROLE pg_monitor");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hlo);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLBindParameter(hlo, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 1, 0,
						  &lo_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hlo);
	rc = SQLExecDirect(hlo, (SQLCHAR *) "INSERT INTO lo_uploads VALUES (?)",
					   SQL_NTS);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLExecDirect did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hlo);
		exit(1);
	}
	rc = SQLParamData(hlo, &token);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLParamData did not return SQL_NEED_DATA",
				   SQL_HANDLE_STMT, hlo);
		exit(1);
	}
	rc = SQLPutData(hlo, "abc", 3);
	if (SQL_SUCCEEDED(rc))
	{
		printf("lo_creat succeeded without EXECUTE on it\n");
		exit(1);
	}
	printf("the large object was refused\n");
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hlo);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hlo);

	exec_or_exit(hother, "SELECT 1");
	exec_or_exit(hother, "RESET ROLE");
	rc = SQLExecDirect(hother, (SQLCHAR *)
					   "SELECT id, body FROM notes WHERE id = 4", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hother);
	print_result(hother);
	rc = SQLFreeStmt(hother, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	/*
	 * One thread starts an upload and another one finishes it, one after
	 * the other. The second one must not wait for the first.
	 */
	run_in_thread(start_upload, NULL);
	run_in_thread(finish_upload, NULL);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hupload);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hupload);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLExecDirect(hother, (SQLCHAR *) "SELECT data FROM uploads",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hother);
	print_result(hother);
	rc = SQLFreeStmt(hother, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);

	rc = SQLFreeStmt(hother, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hother);
	rc = SQLFreeStmt(hstmt, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	test_disconnect();

	return 0;
}
