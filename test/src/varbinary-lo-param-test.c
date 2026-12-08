/*
 * A binary parameter bound as SQL_VARBINARY or SQL_BINARY whose target
 * column is a large object ("lo" domain over oid) must be stored as a large
 * object, both with data at execution and with a plain bound buffer, when
 * the driver does not use server-side prepare. A bytea target must keep
 * working. A bound buffer for an oid target is stored as a large object, as
 * for SQL_LONGVARBINARY, and a data at execution value for one must fail
 * rather than store oid 0. A statement whose parameter type the server
 * cannot determine must run.
 *
 * GitHub issue #262.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define PAYLOAD_LEN 300

static unsigned char payload[PAYLOAD_LEN];

/*
 * Insert the payload with the given statement, binding the parameter as
 * SQL_C_BINARY and the SQL type 'sqltype', SQL_VARBINARY or SQL_BINARY.
 * With 'at_exec' the data is sent with SQLParamData and SQLPutData in two
 * chunks. With 'may_fail' the SQLSTATE of a failure is printed instead of
 * ending the test. The message is not printed because it holds the whole
 * payload.
 */
static void
insert_binary(HSTMT hstmt, const char *sql, SQLSMALLINT sqltype,
			  int at_exec, int may_fail)
{
	SQLRETURN	rc;
	SQLLEN		cbParam;
	SQLPOINTER	paramId = NULL;

	printf("%s (%s%s)\n", sql,
		   at_exec ? "data at execution" : "bound buffer",
		   SQL_BINARY == sqltype ? ", SQL_BINARY" : "");

	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);

	cbParam = at_exec ? SQL_LEN_DATA_AT_EXEC(PAYLOAD_LEN) : PAYLOAD_LEN;
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_BINARY, sqltype,
						  PAYLOAD_LEN, 0,
						  at_exec ? (SQLPOINTER) 1 : (SQLPOINTER) payload,
						  at_exec ? 0 : PAYLOAD_LEN,
						  &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	rc = SQLExecute(hstmt);
	if (at_exec)
	{
		if (rc != SQL_NEED_DATA)
		{
			print_diag("SQLExecute did not return SQL_NEED_DATA",
					   SQL_HANDLE_STMT, hstmt);
			exit(1);
		}
		rc = SQLParamData(hstmt, &paramId);
		if (rc != SQL_NEED_DATA)
		{
			print_diag("SQLParamData did not return SQL_NEED_DATA",
					   SQL_HANDLE_STMT, hstmt);
			exit(1);
		}
		rc = SQLPutData(hstmt, payload, 100);
		CHECK_STMT_RESULT(rc, "SQLPutData (1) failed", hstmt);
		rc = SQLPutData(hstmt, payload + 100, PAYLOAD_LEN - 100);
		CHECK_STMT_RESULT(rc, "SQLPutData (2) failed", hstmt);
		rc = SQLParamData(hstmt, &paramId);
	}
	if (may_fail && !SQL_SUCCEEDED(rc))
	{
		SQLCHAR		sqlstate[6] = "";
		SQLINTEGER	nativeerror;
		SQLSMALLINT	textlen;

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, &nativeerror,
					  NULL, 0, &textlen);
		printf("insert failed with SQLSTATE %s\n", sqlstate);
	}
	else
		CHECK_STMT_RESULT(rc, "insert failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
insert_varbinary(HSTMT hstmt, const char *sql, int at_exec, int may_fail)
{
	insert_binary(hstmt, sql, SQL_VARBINARY, at_exec, may_fail);
}

/*
 * Run "SELECT ? IS NULL" with a SQL_VARBINARY parameter. The server cannot
 * determine the type of that parameter, so it cannot be described.
 */
static void
select_is_null(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLLEN		cbParam = 3;

	printf("SELECT ? IS NULL\n");
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_BINARY, SQL_VARBINARY, 3, 0,
						  payload, 3, &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT ? IS NULL", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT ? IS NULL failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * Run a statement with one 3-byte parameter bound as the given SQL type.
 * Print "ok" when it succeeds, or the SQLSTATE of the failure.
 */
static void
exec_binary(HSTMT hstmt, const char *sql, SQLSMALLINT sqltype)
{
	SQLRETURN	rc;
	SQLLEN		cbParam = 3;

	printf("%s (%s)\n", sql,
		   SQL_LONGVARBINARY == sqltype ? "SQL_LONGVARBINARY" :
		   SQL_BINARY == sqltype ? "SQL_BINARY" : "SQL_VARBINARY");
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_BINARY, sqltype, 3, 0,
						  payload, 3, &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("ok\n");
	else
	{
		SQLCHAR		sqlstate[6] = "";
		SQLINTEGER	nativeerror;
		SQLSMALLINT	textlen;

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, sqlstate, &nativeerror,
					  NULL, 0, &textlen);
		printf("failed with SQLSTATE %s\n", sqlstate);
	}
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * Run statements one after another on one handle without SQL_RESET_PARAMS
 * between them, so the parameter binding stays the same. The type the
 * server described for one statement must not decide how the next one
 * sends the parameter.
 */
static void
same_binding(HSTMT hstmt)
{
	static const char *const sqls[] = {
		"INSERT INTO varbinlo (id, lo_col) VALUES (9, ?)",
		"INSERT INTO varbinlo (id, ba) VALUES (10, ?)",
		"INSERT INTO varbinlo (id, ba) VALUES (11, ?)",
		"INSERT INTO varbinlo (id, lo_col) VALUES (12, ?)",
	};
	SQLRETURN	rc;
	SQLLEN		cbParam = PAYLOAD_LEN;
	int			i;

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_BINARY, SQL_VARBINARY,
						  PAYLOAD_LEN, 0, payload, PAYLOAD_LEN,
						  &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	for (i = 0; i < 4; i++)
	{
		/* The first two run directly, the other two are prepared. */
		printf("%s (same binding)\n", sqls[i]);
		if (i < 2)
			rc = SQLExecDirect(hstmt, (SQLCHAR *) sqls[i], SQL_NTS);
		else
		{
			rc = SQLPrepare(hstmt, (SQLCHAR *) sqls[i], SQL_NTS);
			CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
			rc = SQLExecute(hstmt);
		}
		CHECK_STMT_RESULT(rc, "insert failed", hstmt);
		rc = SQLFreeStmt(hstmt, SQL_CLOSE);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	}
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
show(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * A SQL_VARBINARY parameter for an lo column must be described when the
 * statement is in a transaction that has statement-level rollback. Use a
 * separate connection with Protocol=7.4-2, because 7.4-0 and 7.4-1 cannot
 * describe a statement in a transaction.
 *
 * With autocommit off, the first insert starts the transaction. The next
 * two run inside it, once with a bound buffer and once with data at
 * execution. The application then starts a transaction itself with SQL
 * "BEGIN" in autocommit mode, and inserts both ways inside it.
 */
static void
lo_in_manual_transaction(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	printf("lo inserts in a manual transaction\n");
	test_connect_ext("UseServerSidePrepare=0;Protocol=7.4-2");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_STMT_RESULT(rc, "SQLAllocHandle failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE varbinlo_trans "
		"(id int4, lo_col lo)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
					   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	insert_varbinary(hstmt,
		"INSERT INTO varbinlo_trans (id, lo_col) VALUES (1, ?)", 0, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo_trans (id, lo_col) VALUES (2, ?)", 0, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo_trans (id, lo_col) VALUES (3, ?)", 1, 0);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
					   (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	printf("BEGIN\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "BEGIN", SQL_NTS);
	CHECK_STMT_RESULT(rc, "BEGIN failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo_trans (id, lo_col) VALUES (4, ?)", 0, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo_trans (id, lo_col) VALUES (5, ?)", 1, 0);
	printf("COMMIT\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "COMMIT", SQL_NTS);
	CHECK_STMT_RESULT(rc, "COMMIT failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	show(hstmt,
		 "SELECT id, octet_length(lo_get(lo_col)) "
		 "FROM varbinlo_trans ORDER BY id");
	show(hstmt,
		 "SELECT lo_unlink(lo_col) FROM varbinlo_trans "
		 "WHERE lo_col IS NOT NULL");

	test_disconnect();
}

/*
 * With autocommit off, the first statement opens the transaction. Without
 * statement-level rollback, that BEGIN has no savepoint after it, so a
 * rejected describe would abort the transaction. "SELECT ? IS NULL" must
 * run there, and so must the statements after it in the same transaction.
 * The connection sets Protocol itself, because the generated odbc.ini of
 * a plain installcheck uses statement-level rollback.
 */
static void
first_statement_in_transaction(const char *protocol)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		params[64];

	printf("first statement in a transaction, Protocol=%s\n", protocol);
	snprintf(params, sizeof(params),
			 "UseServerSidePrepare=0;Protocol=%s", protocol);
	test_connect_ext(params);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_STMT_RESULT(rc, "SQLAllocHandle failed", hstmt);

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
					   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	select_is_null(hstmt);
	select_is_null(hstmt);
	show(hstmt, "SELECT 1");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	test_disconnect();
}

/*
 * With server-side prepare, SQLDescribeParam describes the parameter of an
 * oid column as oid. When lo is a domain over oid, a bound SQL_VARBINARY
 * buffer for it is stored as a large object, as a SQL_LONGVARBINARY one
 * is.
 */
static void
oid_with_server_prepare(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbParam = PAYLOAD_LEN;
	SQLSMALLINT	sqltype, decdigits, nullable;
	SQLULEN		colsize;

	printf("oid column with server-side prepare\n");
	test_connect_ext("UseServerSidePrepare=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_STMT_RESULT(rc, "SQLAllocHandle failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE varbinlo_oid (o oid)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	rc = SQLPrepare(hstmt, (SQLCHAR *)
		"INSERT INTO varbinlo_oid (o) VALUES (?)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLDescribeParam(hstmt, 1, &sqltype, &colsize, &decdigits,
						  &nullable);
	CHECK_STMT_RESULT(rc, "SQLDescribeParam failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_VARBINARY, PAYLOAD_LEN, 0, payload,
						  PAYLOAD_LEN, &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	show(hstmt, "SELECT octet_length(lo_get(o)) FROM varbinlo_oid");
	show(hstmt, "SELECT lo_unlink(o) FROM varbinlo_oid");

	test_disconnect();
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			i;

	/* Every byte value, including 0 and the non-ASCII range. */
	for (i = 0; i < PAYLOAD_LEN; i++)
		payload[i] = (unsigned char) ((i * 7 + 3) % 256);

	test_connect_ext("UseServerSidePrepare=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE varbinlo "
		"(id int4, lo_col lo, ba bytea, o oid)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (1, ?)", 1, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (2, ?)", 0, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, ba) VALUES (3, ?)", 1, 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, ba) VALUES (4, ?)", 0, 0);
	/*
	 * An oid target: data at execution fails, a bound buffer is stored as
	 * a large object because lo is a domain over oid.
	 */
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, o) VALUES (5, ?)", 1, 1);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, o) VALUES (6, ?)", 0, 1);

	select_is_null(hstmt);

	/*
	 * Only the SQL_BINARY and SQL_VARBINARY describe of a single command
	 * runs the statement after the server rejects it with 42P18. With
	 * SQL_LONGVARBINARY the statement fails, alone and in a query with
	 * more than one command, and the sequence shows that no command of
	 * that query ran. A query with more than one command is not described
	 * for SQL_VARBINARY: the parameter is sent as bytea, so the query
	 * runs once, and an insert into an lo column fails with 22P02 before
	 * the nextval() after it runs.
	 */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY SEQUENCE varbinlo_seq", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE SEQUENCE failed", hstmt);
	exec_binary(hstmt, "SELECT ? IS NULL", SQL_LONGVARBINARY);
	exec_binary(hstmt, "SELECT ? IS NULL; SELECT nextval('varbinlo_seq')",
				SQL_LONGVARBINARY);
	show(hstmt, "SELECT last_value, is_called FROM varbinlo_seq");
	exec_binary(hstmt, "SELECT ? IS NULL; SELECT nextval('varbinlo_seq')",
				SQL_VARBINARY);
	show(hstmt, "SELECT last_value, is_called FROM varbinlo_seq");
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (8, ?); "
		"SELECT nextval('varbinlo_seq')", 0, 1);
	show(hstmt, "SELECT last_value, is_called FROM varbinlo_seq");

	/*
	 * This is the first statement after autocommit was turned off, so the
	 * describe itself may start the transaction. A rejected Parse must not
	 * leave that transaction aborted. The INSERT and the second call below
	 * then run with a transaction already in progress.
	 */
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	select_is_null(hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO varbinlo (id) VALUES (7)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	select_is_null(hstmt);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	show(hstmt, "SELECT id FROM varbinlo WHERE id >= 5 ORDER BY id");

	same_binding(hstmt);

	/* SQL_BINARY maps to bytea as SQL_VARBINARY does. */
	insert_binary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (13, ?)",
		SQL_BINARY, 1, 0);
	insert_binary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (14, ?)",
		SQL_BINARY, 0, 0);
	insert_binary(hstmt,
		"INSERT INTO varbinlo (id, ba) VALUES (15, ?)",
		SQL_BINARY, 0, 0);
	exec_binary(hstmt, "SELECT ? IS NULL", SQL_BINARY);
	show(hstmt,
		"SELECT id, lo_col IS NOT NULL AS is_lo, ba IS NOT NULL AS is_bytea, "
		"octet_length(coalesce(lo_get(lo_col), ba)) AS len "
		"FROM varbinlo WHERE id >= 9 ORDER BY id");

	/* The expected digest is of the same bytes, built on the server. */
	show(hstmt,
		"SELECT id, octet_length(coalesce(lo_get(lo_col), ba)) AS len, "
		"md5(coalesce(lo_get(lo_col), ba)) = "
		"md5((SELECT string_agg(set_byte('\\x00'::bytea, 0, "
		"(g * 7 + 3) % 256), ''::bytea ORDER BY g) "
		"FROM generate_series(0, 299) g)) AS matches "
		"FROM varbinlo WHERE id <= 4 ORDER BY id");

	show(hstmt,
		"SELECT lo_unlink(lo_col) FROM varbinlo WHERE lo_col IS NOT NULL");

	test_disconnect();

	lo_in_manual_transaction();
	first_statement_in_transaction("7.4-1");
	first_statement_in_transaction("7.4-0");
	oid_with_server_prepare();

	return 0;
}
