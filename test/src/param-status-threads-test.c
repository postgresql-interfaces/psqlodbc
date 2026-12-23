/*
 * Scan a statement's text on one thread while another thread runs queries
 * on another statement on the same connection.
 *
 * The driver asks libpq for standard_conforming_strings each time it
 * meets a literal in the text that it scans. SQLNumParams makes such a
 * scan. libpq keeps the settings that the server reports in a list. Any
 * reply can bring a new value of a setting. libpq then frees the entry
 * of that setting and puts a new entry first in the list. Here
 * application_name changes with every query of the other thread, so the
 * lookup of standard_conforming_strings reads the application_name
 * entry before it reaches its own entry. The lookup must be made under
 * the connection's lock, or it can read the entry that the other thread
 * has just freed.
 *
 * The test does not change standard_conforming_strings itself:
 * PostgreSQL 19 refuses to turn it off.
 *
 * A race cannot be shown deterministically. This is a stress test: it
 * checks that every query succeeds and that every SQLPrepare and
 * SQLNumParams returns the expected result. The driver without the lock
 * can pass it too, unless a sanitizer traps the read of freed memory.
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

#define ITERATIONS 10000

static HSTMT hstmt_query = SQL_NULL_HSTMT;
static HSTMT hstmt_scan = SQL_NULL_HSTMT;
static volatile int done;
static int queries_done;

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

/* have the server report a new application_name with every query */
static THREAD_FUNC
worker(void *arg)
{
	int		i;
	SQLRETURN	rc;
	char		query[80];

	for (i = 0; i < ITERATIONS; i++)
	{
		snprintf(query, sizeof(query),
				 "SELECT set_config('application_name', "
				 "'param-status-%d', false)", i);
		rc = SQLExecDirect(hstmt_query, (SQLCHAR *) query, SQL_NTS);
		if (!SQL_SUCCEEDED(rc))
		{
			print_diag("SQLExecDirect failed", SQL_HANDLE_STMT,
					   hstmt_query);
			break;
		}
		queries_done++;
		SQLFreeStmt(hstmt_query, SQL_CLOSE);
	}
	done = 1;
	THREAD_RETURN;
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	thread_t	tw;
	SQLSMALLINT	nparams;
	int			unexpected = 0;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_query);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt_scan);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	start_thread(&tw, worker, NULL);
	do
	{
		/* the literals are what make the scan ask for the setting */
		rc = SQLPrepare(hstmt_scan, (SQLCHAR *)
						"SELECT 'a', 'b', 'c' WHERE 'd' <> ?", SQL_NTS);
		if (!SQL_SUCCEEDED(rc))
			unexpected++;
		nparams = -1;
		rc = SQLNumParams(hstmt_scan, &nparams);
		if (!SQL_SUCCEEDED(rc) || 1 != nparams)
			unexpected++;
	} while (!done);
	join_thread(tw);

	printf("%d of %d queries succeeded\n", queries_done, ITERATIONS);
	printf("%d unexpected results of SQLPrepare and SQLNumParams "
		   "on the other statement\n", unexpected);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_query);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt_scan);
	test_disconnect();

	return 0;
}
