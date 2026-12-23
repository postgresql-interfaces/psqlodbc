/*
 * Execute a statement with an array of parameters while another thread
 * fails a statement on the same connection.
 *
 * When SQLExecute describes the parameters before it executes the first
 * row, the describe sets the savepoint of the call and takes the
 * connection's lock. The call must keep the lock while it executes the
 * rows, because the savepoint stays the rollback point of the
 * connection. Without the lock, a statement on another thread can get
 * the connection between two rows and run under that savepoint. When
 * that statement fails, its rollback removes the rows inserted so far.
 * SQLExecute reports all of them as inserted.
 *
 * A race cannot be shown deterministically: the long second parameter
 * only keeps the driver busy between two rows. A driver that releases the
 * lock can lose rows, fail, or hang with the driver and the server each
 * waiting for the other. With the lock held for the whole call the result
 * is always the same. A watchdog thread ends the test with a failure after
 * TIME_LIMIT seconds, so a driver that hangs fails the test instead of
 * stopping the suite.
 *
 * The last case checks that a described statement does not hold the
 * lock while it waits for data at execution: a query on another
 * thread must complete before the data is sent.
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
#define sleep_a_little() Sleep(1)
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#define sleep_a_little() usleep(1000)
#endif

#define ROWS 200
#define TIME_LIMIT 120
#define CODE_LEN 5
#define TEXT_LEN 50000

static HSTMT hstmt_fail = SQL_NULL_HSTMT;
static volatile SQLULEN rows_processed;
static volatile int import_done;
static SQLRETURN fail_rc;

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

static THREAD_FUNC
watchdog(void *arg)
{
#ifdef WIN32
	Sleep(TIME_LIMIT * 1000);
#else
	sleep(TIME_LIMIT);
#endif
	printf("the test did not finish in %d seconds\n", TIME_LIMIT);
	fflush(stdout);
	_exit(1);
	THREAD_RETURN;
}

/* fail a statement after SQLExecute has processed ROWS / 10 rows */
static THREAD_FUNC
worker(void *arg)
{
	while (rows_processed < ROWS / 10 && !import_done)
		sleep_a_little();
	fail_rc = SQLExecDirect(hstmt_fail, (SQLCHAR *) "SELECT 100 / 0",
							SQL_NTS);
	SQLFreeStmt(hstmt_fail, SQL_CLOSE);
	THREAD_RETURN;
}

static volatile int query_done;

static THREAD_FUNC
query_worker(void *arg)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt_fail, (SQLCHAR *) "SELECT 1", SQL_NTS);
	if (!SQL_SUCCEEDED(rc))
		print_diag("SELECT 1 failed", SQL_HANDLE_STMT, hstmt_fail);
	SQLFreeStmt(hstmt_fail, SQL_CLOSE);
	query_done = 1;
	THREAD_RETURN;
}

/*
 * Prepare an INSERT whose first parameter is described, and send the
 * second one at execution, while another thread runs a query.
 */
static void
test_need_data(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	thread_t	tq;
	char		code[CODE_LEN + 1] = "zzzzz";
	SQLLEN		code_len = SQL_NTS;
	SQLLEN		text_len = SQL_DATA_AT_EXEC;
	PTR			param_id;
	int			waited;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  CODE_LEN, 0, code, sizeof(code), &code_len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR,
						  SQL_LONGVARCHAR, TEXT_LEN, 0, (PTR) 2, 0,
						  &text_len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLPrepare(hstmt, (SQLCHAR *) "INSERT INTO codes VALUES (?, ?)",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLExecute did not ask for data", SQL_HANDLE_STMT,
				   hstmt);
		exit(1);
	}

	start_thread(&tq, query_worker, NULL);
	for (waited = 0; !query_done && waited < 10000; waited++)
		sleep_a_little();
	if (!query_done)
	{
		printf("the query of the other thread waits for the data\n");
		exit(1);
	}
	join_thread(tq);
	printf("the query of the other thread completed during SQL_NEED_DATA\n");

	rc = SQLParamData(hstmt, &param_id);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQLParamData did not ask for data", SQL_HANDLE_STMT,
				   hstmt);
		exit(1);
	}
	rc = SQLPutData(hstmt, "data at execution", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
	rc = SQLParamData(hstmt, &param_id);
	CHECK_STMT_RESULT(rc, "SQLParamData failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT description FROM codes WHERE code = 'zzzzz'", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	static char codes[ROWS][CODE_LEN + 1];
	static char text[ROWS][TEXT_LEN + 1];
	static SQLLEN lens[ROWS];
	static SQLUSMALLINT status[ROWS];
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	thread_t	tw, tdog;
	int			i, succeeded = 0;

	start_thread(&tdog, watchdog, NULL);

	for (i = 0; i < ROWS; i++)
	{
		snprintf(codes[i], sizeof(codes[i]), "%05d", i);
		memset(text[i], 'a' + i % 26, TEXT_LEN);
		lens[i] = SQL_NTS;
	}

	/* statement-level rollback and one round trip per row */
	test_connect_ext("Protocol=7.4-2;BatchSize=1");
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_fail);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "CREATE TEMPORARY TABLE codes "
					   "(code varchar(5), description text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/*
	 * The driver asks the server whether a 5 characters wide parameter
	 * is a boolean before it executes the statement.
	 */
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  CODE_LEN, 0, codes, sizeof(codes[0]), lens);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR,
						  SQL_LONGVARCHAR, TEXT_LEN, 0, text,
						  sizeof(text[0]), lens);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER) ROWS, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAM_STATUS_PTR, status, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMS_PROCESSED_PTR,
						(SQLPOINTER) &rows_processed, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLPrepare(hstmt, (SQLCHAR *) "INSERT INTO codes VALUES (?, ?)",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);

	start_thread(&tw, worker, NULL);
	rc = SQLExecute(hstmt);
	import_done = 1;
	join_thread(tw);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);

	for (i = 0; i < ROWS; i++)
	{
		if (SQL_PARAM_SUCCESS == status[i])
			succeeded++;
	}
	printf("%d of %d rows reported as inserted\n", succeeded, ROWS);
	printf("the statement of the other thread %s\n",
		   SQL_ERROR == fail_rc ? "failed as expected" : "did not fail");

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER) 1, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT count(*) AS rows_in_the_table FROM codes", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	test_need_data();

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_fail);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	return 0;
}
