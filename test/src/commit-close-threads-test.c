/*
 * Commit on one thread while another thread closes its cursor, on the
 * same connection, each thread with a statement handle of its own.
 *
 * With UseDeclareFetch=1 a commit closes the cursors of every statement
 * of the connection that have reached the end of their result. It does
 * that under the connection's lock. The thread that owns such a
 * statement also closes the cursor and frees the result. That thread
 * must take the connection's lock too. Without the lock, both threads
 * close the cursor and both free the cursor's name. The second close
 * fails, and that makes the commit fail.
 *
 * A race cannot be shown deterministically. This is a stress test: it
 * checks that every commit and every query succeeds.
 */
#include <stdio.h>
#include <stdlib.h>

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

#define COMMITS 5000
#define ROWS 3

static HSTMT hstmt_reader = SQL_NULL_HSTMT;
static HSTMT hstmt_writer = SQL_NULL_HSTMT;
static volatile int done;
static int failed_commits;
static int failed_queries;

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
 * Until the writer is done, run a small query, fetch all of it and close
 * the cursor. The rows arrive with the first FETCH, so the cursor is at
 * the end of its result from then on and a commit closes it.
 */
static THREAD_FUNC
reader(void *arg)
{
	SQLRETURN	rc;
	int			rows;

	while (!done)
	{
		rows = 0;
		rc = SQLExecDirect(hstmt_reader, (SQLCHAR *)
			"SELECT g FROM generate_series(1, 3) g", SQL_NTS);
		if (SQL_SUCCEEDED(rc))
		{
			while (SQL_SUCCEEDED(rc = SQLFetch(hstmt_reader)))
				rows++;
		}
		if (SQL_NO_DATA != rc || ROWS != rows)
		{
			if (!failed_queries++)
				print_diag("query failed", SQL_HANDLE_STMT, hstmt_reader);
		}
		SQLFreeStmt(hstmt_reader, SQL_CLOSE);
	}
	THREAD_RETURN;
}

/* insert a row and commit, COMMITS times */
static THREAD_FUNC
writer(void *arg)
{
	SQLRETURN	rc;
	int			i;

	for (i = 0; i < COMMITS; i++)
	{
		rc = SQLExecDirect(hstmt_writer, (SQLCHAR *)
			"INSERT INTO commit_close_log VALUES (1)", SQL_NTS);
		if (SQL_SUCCEEDED(rc))
			rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
		if (!SQL_SUCCEEDED(rc))
		{
			if (!failed_commits++)
				print_diag("commit failed", SQL_HANDLE_DBC, conn);
			SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
		}
	}
	done = 1;
	THREAD_RETURN;
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	thread_t	t1, t2;

	test_connect_ext("UseDeclareFetch=1;Fetch=10");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_reader);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_writer);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt_writer, (SQLCHAR *)
		"CREATE TEMPORARY TABLE commit_close_log (n int)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt_writer);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	start_thread(&t1, reader, NULL);
	start_thread(&t2, writer, NULL);
	join_thread(t2);
	join_thread(t1);
	printf("%d of %d commits failed, %d queries failed\n",
		   failed_commits, COMMITS, failed_queries);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_writer);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_reader);
	test_disconnect();

	return 0;
}
