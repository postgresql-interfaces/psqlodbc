/*
 * Test a connection enlisted in an MSDTC transaction, on Windows only.
 *
 * The commit of the MSDTC transaction must keep the enlisted connection's
 * work, and the abort must discard it. An abort does not end the
 * enlistment: the application does. Between the two the driver must
 * refuse the connection's statements, because they would run outside any
 * transaction and be committed one by one.
 *
 * Two connections enlisted in one transaction make MSDTC run a two-phase
 * commit: both must keep their work on a commit and lose it on an abort.
 *
 * MSDTC opens connections of its own through pgxalib. They must use the
 * TLS mode of the application's connection, even when libpq took that
 * mode from PGSSLMODE, which the MSDTC process does not have.
 *
 * A connection made with Driver={name} in place of a data source must
 * enlist like any other.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifdef WIN32
#define COBJMACROS
#include <transact.h>
#include <txdtc.h>
#include <xolehlp.h>

#pragma comment(lib, "xolehlp.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

#ifndef SQL_ATTR_ENLIST_IN_DTC
#define SQL_ATTR_ENLIST_IN_DTC	1207
#endif
#ifndef SQL_DTC_DONE
#define SQL_DTC_DONE			0L
#endif

static ITransactionDispenser *dispenser = NULL;

/*
 * The role of the TLS case. The server must have a pg_hba.conf line that
 * refuses it without TLS: hostnossl all msdtc_tls_only all reject
 */
#define TLS_ROLE	"msdtc_tls_only"
#define TLS_LOGIN	"UID=" TLS_ROLE ";PWD=" TLS_ROLE

/*
 * Open another connection to the test data source. Return SQL_NULL_HDBC
 * if it fails and may_fail is set.
 */
static HDBC
connect_more(const char *extraparams, int may_fail)
{
	SQLRETURN	rc;
	HDBC		hdbc = SQL_NULL_HDBC;
	char		connstr[1024];
	const char *common;

	common = getenv("COMMON_CONNECTION_STRING_FOR_REGRESSION_TEST");
	if (common && common[0])
		snprintf(connstr, sizeof(connstr), "DSN=%s;%s;%s", get_test_dsn(),
				 common, extraparams);
	else
		snprintf(connstr, sizeof(connstr), "DSN=%s;%s", get_test_dsn(),
				 extraparams);
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &hdbc);
	CHECK_CONN_RESULT(rc, "failed to allocate a connection handle", conn);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		if (!may_fail)
		{
			print_diag("SQLDriverConnect failed", SQL_HANDLE_DBC, hdbc);
			exit(1);
		}
		SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
		return SQL_NULL_HDBC;
	}
	return hdbc;
}

static void
disconnect_more(HDBC hdbc)
{
	SQLRETURN	rc;

	rc = SQLDisconnect(hdbc);
	CHECK_CONN_RESULT(rc, "SQLDisconnect failed", hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

static void
exec_ok(HDBC hdbc, char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", hdbc);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* Run a query that returns one row of two integers. */
static void
query_two_ints(HDBC hdbc, char *sql, SQLINTEGER *first, SQLINTEGER *second)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	*first = *second = -1;
	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", hdbc);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_SLONG, first, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLGetData(hstmt, 2, SQL_C_SLONG, second, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * MSDTC tells the driver about the abort on a thread of its own, so a
 * statement sent right after ITransaction::Abort() can run in the
 * transaction, which is then rolled back. Send the statement until the
 * driver refuses it, for ten seconds at most, and print the reason. A
 * statement that ran after the rollback leaves its row in the table.
 */
static void
exec_until_refused(HDBC hdbc, char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			i;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", hdbc);
	for (i = 0; i < 100; i++)
	{
		rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
		if (!SQL_SUCCEEDED(rc))
			break;
		SQLFreeStmt(hstmt, SQL_CLOSE);
		Sleep(100);
	}
	if (SQL_SUCCEEDED(rc))
		printf("the statement ran\n");
	else
	{
		printf("the statement failed\n");
		print_diag(NULL, SQL_HANDLE_STMT, hstmt);
	}
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
print_table(HDBC hdbc)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", hdbc);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id FROM msdtc_test ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static ITransaction *
begin_transaction(void)
{
	ITransaction *tx = NULL;
	HRESULT		hr;

	hr = ITransactionDispenser_BeginTransaction(dispenser, NULL,
			ISOLATIONLEVEL_READCOMMITTED, 0, NULL, &tx);
	if (FAILED(hr))
	{
		printf("BeginTransaction failed: 0x%08lx\n", (unsigned long) hr);
		exit(1);
	}
	return tx;
}

static void
enlist(HDBC hdbc, ITransaction *tx)
{
	SQLRETURN	rc;

	rc = SQLSetConnectAttr(hdbc, SQL_ATTR_ENLIST_IN_DTC, (SQLPOINTER) tx,
						   SQL_IS_POINTER);
	CHECK_CONN_RESULT(rc, "enlisting in the MSDTC transaction failed", hdbc);
	printf("enlisted\n");
}

static void
end_enlistment(HDBC hdbc)
{
	SQLRETURN	rc;

	rc = SQLSetConnectAttr(hdbc, SQL_ATTR_ENLIST_IN_DTC,
						   (SQLPOINTER) SQL_DTC_DONE, SQL_IS_INTEGER);
	CHECK_CONN_RESULT(rc, "ending the enlistment failed", hdbc);
	printf("enlistment ended\n");
}

/*
 * ITransaction::Commit() returns when every connection has prepared.
 * MSDTC sends the commit of the prepared transactions after that, so
 * wait, for ten seconds at most, until the server has no prepared
 * transaction left and both rows are there.
 */
static void
wait_for_two_phase_commit(HDBC observer)
{
	SQLINTEGER	rows = -1, prepared = -1;
	int			i;

	for (i = 0; i < 100; i++)
	{
		query_two_ints(observer,
			"SELECT (SELECT count(*) FROM msdtc_test WHERE id IN (5, 6)),"
			" (SELECT count(*) FROM pg_prepared_xacts"
			"  WHERE database = current_database())",
			&rows, &prepared);
		if (2 == rows && 0 == prepared)
			break;
		Sleep(100);
	}
	printf("rows committed: %d, prepared transactions left: %d\n",
		   (int) rows, (int) prepared);
}

/* One transaction over two connections: committed, then aborted. */
static void
test_two_connections(void)
{
	ITransaction *tx;
	HRESULT		hr;
	HDBC		conn2, observer;

	conn2 = connect_more("", FALSE);
	observer = connect_more("", FALSE);

	printf("\ntwo connections, commit\n");
	tx = begin_transaction();
	enlist(conn, tx);
	enlist(conn2, tx);
	exec_ok(conn, "INSERT INTO msdtc_test VALUES (5)");
	exec_ok(conn2, "INSERT INTO msdtc_test VALUES (6)");
	hr = ITransaction_Commit(tx, FALSE, 0, 0);
	printf("Commit %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	wait_for_two_phase_commit(observer);
	end_enlistment(conn);
	end_enlistment(conn2);
	print_table(observer);

	printf("\ntwo connections, abort\n");
	tx = begin_transaction();
	enlist(conn, tx);
	enlist(conn2, tx);
	exec_ok(conn, "INSERT INTO msdtc_test VALUES (7)");
	exec_ok(conn2, "INSERT INTO msdtc_test VALUES (8)");
	hr = ITransaction_Abort(tx, NULL, FALSE, FALSE);
	printf("Abort %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	exec_until_refused(conn, "INSERT INTO msdtc_test VALUES (9)");
	exec_until_refused(conn2, "INSERT INTO msdtc_test VALUES (10)");
	end_enlistment(conn);
	end_enlistment(conn2);
	print_table(observer);

	disconnect_more(observer);
	disconnect_more(conn2);
}

/*
 * With XaOpt=3 the enlistment makes MSDTC connect to the server at once,
 * and fails if that connection fails. The connection string has no
 * SSLmode, so libpq takes the mode from PGSSLMODE, which only this
 * process has. The server must refuse the role TLS_ROLE without TLS, so
 * the enlistment succeeds only if MSDTC connected with TLS.
 */
static void
test_tls_mode(void)
{
	ITransaction *tx;
	HRESULT		hr;
	SQLRETURN	rc;
	HDBC		tls;
	SQLINTEGER	conns, with_tls;

	printf("\nTLS mode from PGSSLMODE\n");
	tls = connect_more(TLS_LOGIN ";SSLmode=disable", TRUE);
	if (SQL_NULL_HDBC != tls)
	{
		printf("the server accepts " TLS_ROLE " without TLS: skipped\n");
		disconnect_more(tls);
		return;
	}
	_putenv("PGSSLMODE=require");
	tls = connect_more(TLS_LOGIN ";SSLmode=;XaOpt=3", TRUE);
	if (SQL_NULL_HDBC == tls)
	{
		printf("the server does not accept " TLS_ROLE " with TLS: skipped\n");
		_putenv("PGSSLMODE=");
		return;
	}
	query_two_ints(tls,
		"SELECT count(*), count(*) FILTER (WHERE ssl) FROM pg_stat_ssl"
		" WHERE pid = pg_backend_pid()", &conns, &with_tls);
	printf("the application's connection uses TLS: %s\n",
		   1 == with_tls ? "yes" : "no");

	tx = begin_transaction();
	rc = SQLSetConnectAttr(tls, SQL_ATTR_ENLIST_IN_DTC, (SQLPOINTER) tx,
						   SQL_IS_POINTER);
	if (SQL_SUCCEEDED(rc))
		printf("enlisted: the connection of MSDTC uses TLS\n");
	else
		print_diag("the connection of MSDTC failed", SQL_HANDLE_DBC, tls);
	hr = ITransaction_Commit(tx, FALSE, 0, 0);
	printf("Commit %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	if (SQL_SUCCEEDED(rc))
		end_enlistment(tls);
	disconnect_more(tls);
	_putenv("PGSSLMODE=");
}

/*
 * Connect with Driver={name} and the settings of the test data source,
 * and enlist that connection. The settings come from the connection
 * string that a connection to the data source returns, and the name of
 * the driver from SQLDataSources().
 */
static void
test_driver_keyword(void)
{
	ITransaction *tx;
	HRESULT		hr;
	SQLRETURN	rc;
	HDBC		hdbc = SQL_NULL_HDBC;
	SQLCHAR		dsn[256], driver[256];
	char		connstr[4096], completed[4096];
	const char *settings;
	SQLUSMALLINT direction = SQL_FETCH_FIRST;
	int			found = 0;

	printf("\nconnection with Driver={name}\n");
	while (!found &&
		   SQL_SUCCEEDED(SQLDataSources(env, direction, dsn, sizeof(dsn),
										NULL, driver, sizeof(driver), NULL)))
	{
		found = (_stricmp((char *) dsn, get_test_dsn()) == 0);
		direction = SQL_FETCH_NEXT;
	}
	if (!found)
	{
		printf("the test data source is not listed\n");
		exit(1);
	}

	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &hdbc);
	CHECK_CONN_RESULT(rc, "failed to allocate a connection handle", conn);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  (SQLCHAR *) completed, sizeof(completed), NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", hdbc);
	disconnect_more(hdbc);

	/* the completed string starts with DSN=name; */
	settings = strchr(completed, ';');
	if (NULL == settings)
	{
		printf("the completed connection string has a DSN only\n");
		exit(1);
	}
	snprintf(connstr, sizeof(connstr), "DRIVER={%s}%s", (char *) driver,
			 settings);
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &hdbc);
	CHECK_CONN_RESULT(rc, "failed to allocate a connection handle", conn);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect with Driver= failed", hdbc);

	tx = begin_transaction();
	enlist(hdbc, tx);
	hr = ITransaction_Commit(tx, FALSE, 0, 0);
	printf("Commit %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	end_enlistment(hdbc);
	disconnect_more(hdbc);
}

int
main(int argc, char **argv)
{
	ITransaction *tx;
	HRESULT		hr;

	test_connect();

	hr = DtcGetTransactionManagerEx(NULL, NULL, &IID_ITransactionDispenser,
									0, NULL, (void **) &dispenser);
	if (FAILED(hr))
	{
		printf("DtcGetTransactionManagerEx failed: 0x%08lx\n",
			   (unsigned long) hr);
		exit(1);
	}

	exec_ok(conn, "DROP TABLE IF EXISTS msdtc_test");
	exec_ok(conn, "CREATE TABLE msdtc_test (id int4)");

	printf("\ncommit\n");
	tx = begin_transaction();
	enlist(conn, tx);
	exec_ok(conn, "INSERT INTO msdtc_test VALUES (1)");
	hr = ITransaction_Commit(tx, FALSE, 0, 0);
	printf("Commit %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	end_enlistment(conn);
	print_table(conn);

	printf("\nabort\n");
	tx = begin_transaction();
	enlist(conn, tx);
	exec_ok(conn, "INSERT INTO msdtc_test VALUES (2)");
	hr = ITransaction_Abort(tx, NULL, FALSE, FALSE);
	printf("Abort %s\n", SUCCEEDED(hr) ? "succeeded" : "failed");
	ITransaction_Release(tx);
	/* enlisted: the driver must not run this outside a transaction */
	exec_until_refused(conn, "INSERT INTO msdtc_test VALUES (3)");
	end_enlistment(conn);
	exec_ok(conn, "INSERT INTO msdtc_test VALUES (4)");
	print_table(conn);

	test_two_connections();
	test_driver_keyword();
	test_tls_mode();

	exec_ok(conn, "DROP TABLE msdtc_test");
	ITransactionDispenser_Release(dispenser);
	test_disconnect();
	return 0;
}

#else	/* WIN32 */

int
main(int argc, char **argv)
{
	printf("MSDTC is a Windows service: test skipped\n");
	return 0;
}

#endif	/* WIN32 */
