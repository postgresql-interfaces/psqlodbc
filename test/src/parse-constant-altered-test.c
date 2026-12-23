/*
 * With Parse=1 the driver itself describes a string constant in the select
 * list, as a VARCHAR of the constant's length. To find the position of
 * that field, the driver expands "*" with the column information that the
 * connection cached when it first read the table. When another connection
 * adds a column to the table after that, the position that the driver
 * computed for the constant is the position of the added column in the
 * result. The server can also give a constant a different type from the
 * one the parser gives it, in a UNION for example.
 *
 * An SQL_C_DEFAULT binding is sized for the type the column was described
 * with, and the fetch stores the C type of the result's column. The test
 * checks two rules for such a column. After the statement has been
 * executed, the driver must not report the parsed description. When the
 * column was described before the execution, the fetch must fail rather
 * than store the other C type. The second rule also holds for a table
 * column described from the cached column information before the
 * execution.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* describe and bind between prepare and execute */
#define BEFORE_EXECUTION	1
/* describe with SQLColAttribute */
#define WITH_COLATTRIBUTE	2

static void
describe_and_fetch(const char *when, const char *sql, SQLUSMALLINT col,
				   int how)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	sqltype;
	SQLULEN		colsize;
	SQLLEN		ind = 0;
	size_t		i, described_size;
	int			touched = 0;
	unsigned char out[64];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	if (how & BEFORE_EXECUTION)
	{
		rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	}
	else
	{
		rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	}

	if (how & WITH_COLATTRIBUTE)
	{
		SQLLEN		value = 0;

		rc = SQLColAttribute(hstmt, col, SQL_DESC_CONCISE_TYPE, NULL, 0,
							 NULL, &value);
		CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
		sqltype = (SQLSMALLINT) value;
		rc = SQLColAttribute(hstmt, col, SQL_DESC_LENGTH, NULL, 0, NULL,
							 &value);
		CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
		colsize = (SQLULEN) value;
	}
	else
	{
		rc = SQLDescribeCol(hstmt, col, NULL, 0, NULL, &sqltype, &colsize,
							NULL, NULL);
		CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	}
	switch (sqltype)
	{
		case SQL_GUID:
			described_size = sizeof(SQLGUID);
			break;
		case SQL_INTEGER:
			described_size = sizeof(SQLINTEGER);
			break;
		default:	/* a string and its terminator */
			described_size = colsize + 1;
			break;
	}
	if (described_size > sizeof(out) / 2)
	{
		printf("%s: unexpected column size\n", when);
		exit(1);
	}

	memset(out, 0x5a, sizeof(out));
	rc = SQLBindCol(hstmt, col, SQL_C_DEFAULT, out, described_size, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	if (how & BEFORE_EXECUTION)
	{
		rc = SQLExecute(hstmt);
		CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	}
	rc = SQLFetch(hstmt);

	for (i = described_size; i < sizeof(out); i++)
		if (out[i] != 0x5a)
			touched = 1;
	printf("%s: described as %s, ", when, datatype_str(sqltype));
	if (SQL_SUCCEEDED(rc))
		printf("fetch succeeded");
	else
	{
		SQLCHAR		state[6] = "";
		SQLINTEGER	native;
		SQLCHAR		msg[256];
		SQLSMALLINT	len;

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, state, &native,
					  msg, sizeof(msg), &len);
		printf("fetch failed, SQLSTATE=%s", (char *) state);
	}
	printf(", bytes after the described size: %s\n",
		   touched ? "overwritten" : "untouched");

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
alter_from_second_connection(const char *sql)
{
	SQLRETURN	rc;
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLCHAR		dsn[1024];

	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "failed to allocate second connection", conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "second SQLDriverConnect failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);
	rc = SQLExecDirect(hstmt2, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "ALTER TABLE failed", hstmt2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);
}

/*
 * The column is described from the cached column information, as int4,
 * and bound with BufferLength 0, which ODBC allows for a fixed-length C
 * type. Another connection makes it int8 before the statement runs.
 */
static void
describe_widen_and_fetch(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	sqltype;
	SQLLEN		ind = 0;
	size_t		i;
	int			touched = 0;
	struct
	{
		SQLINTEGER	value;
		unsigned char guard[12];
	}			out;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLPrepare(hstmt, (SQLCHAR *)
		"SELECT id FROM parse_constant_altered", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLDescribeCol(hstmt, 1, NULL, 0, NULL, &sqltype, NULL, NULL,
						NULL);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	alter_from_second_connection(
		"ALTER TABLE parse_constant_altered ALTER COLUMN id TYPE int8 "
		"USING 4702111234491826754");
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetch(hstmt);
	for (i = 0; i < sizeof(out.guard); i++)
		if (out.guard[i] != 0x5a)
			touched = 1;
	printf("table column described before execution: described as %s, ",
		   datatype_str(sqltype));
	if (SQL_SUCCEEDED(rc))
		printf("fetch succeeded");
	else
	{
		SQLCHAR		state[6] = "";
		SQLINTEGER	native;
		SQLCHAR		msg[256];
		SQLSMALLINT	len;

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, state, &native,
					  msg, sizeof(msg), &len);
		printf("fetch failed, SQLSTATE=%s", (char *) state);
	}
	printf(", bytes after the SQLINTEGER: %s\n",
		   touched ? "overwritten" : "untouched");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	const char *star_query =
		"SELECT *, 'Y' AS active FROM parse_constant_altered";
	const char *union_query =
		"SELECT '12' AS x FROM parse_constant_altered UNION SELECT 3";

	/*
	 * With UseServerSidePrepare=1 the server refuses to execute a prepared
	 * statement whose result type has changed. The driver's own check is
	 * reached only with UseServerSidePrepare=0.
	 */
	test_connect_ext("Parse=1;UseServerSidePrepare=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* A real table, because the second connection must see it. */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE IF EXISTS parse_constant_altered", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TABLE parse_constant_altered (id int4)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO parse_constant_altered VALUES (7)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);

	/* 1. The connection reads the table's columns and caches them. */
	describe_and_fetch("after a star, before ALTER TABLE", star_query, 2, 0);

	/* 2. Add a column from a second connection. */
	alter_from_second_connection(
		"ALTER TABLE parse_constant_altered ADD COLUMN tag uuid "
		"DEFAULT '00112233-4455-6677-8899-aabbccddeeff'");

	/* 3. The second column of the result is the one just added. */
	describe_and_fetch("after a star, described before execution",
					   star_query, 2, BEFORE_EXECUTION);
	describe_and_fetch("after a star, described after execution",
					   star_query, 2, 0);

	/* The server makes this constant an integer. */
	describe_and_fetch("in a UNION, described before execution",
					   union_query, 1, BEFORE_EXECUTION);
	describe_and_fetch("in a UNION, described after execution",
					   union_query, 1, 0);
	describe_and_fetch("in a UNION, SQLColAttribute before execution",
					   union_query, 1, BEFORE_EXECUTION | WITH_COLATTRIBUTE);
	describe_and_fetch("in a UNION, SQLColAttribute after execution",
					   union_query, 1, WITH_COLATTRIBUTE);

	/* 4. A table column described before execution, then widened. */
	describe_widen_and_fetch();

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE parse_constant_altered", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	test_disconnect();
	return 0;
}
