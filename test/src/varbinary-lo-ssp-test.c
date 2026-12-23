/*
 * Test SQL_BINARY and SQL_VARBINARY parameters for an lo column in a
 * statement prepared on the server (UseServerSidePrepare=1).
 *
 * The plan takes the parameter's type from the column, lo. The driver has
 * to ask the server for that type before the first execution. Otherwise
 * it sends these SQL types as binary bytea, and the server reads 4 bytes
 * of data as the oid of a large object. The row then refers to a large
 * object that already exists. Every value must instead be stored in a new
 * large object, including a value of 4 bytes. The same holds for an oid
 * column, because lo is a domain over oid.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static HSTMT hstmt = SQL_NULL_HSTMT;
static SQLUINTEGER ref_oid;

static void
exec_direct(char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * Insert 'len' bytes of 'data' into column 'col' with a new SQLPrepare, as
 * SQL type 'sqltype', from a bound buffer or with data at execution.
 */
static void
insert(char *name, char *col, SQLSMALLINT sqltype, int at_exec,
	   unsigned char *data, SQLLEN len)
{
	SQLRETURN	rc;
	SQLLEN		cb = at_exec ? SQL_DATA_AT_EXEC : len;
	SQLPOINTER	token;
	char		sql[100];

	snprintf(sql, sizeof(sql),
			 "INSERT INTO lo_ssp_tab (name, %s) VALUES ('%s', ?)",
			 col, name);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY, sqltype,
						  len, 0, at_exec ? (SQLPOINTER) 1 : data, len,
						  &cb);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	if (SQL_NEED_DATA == rc)
	{
		rc = SQLParamData(hstmt, &token);
		if (SQL_NEED_DATA == rc)
		{
			rc = SQLPutData(hstmt, data, len);
			CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
			rc = SQLParamData(hstmt, &token);
		}
	}
	if (SQL_SUCCEEDED(rc))
		printf("%s: inserted\n", name);
	else
		print_diag("insert failed", SQL_HANDLE_STMT, hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	unsigned char four[4];
	unsigned char big[300];
	char		sql[500];

	test_connect_ext("UseServerSidePrepare=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_direct("CREATE TEMPORARY TABLE lo_ssp_tab "
				"(name text, l lo, o oid)");

	/* A large object that already exists, and its oid as 4 bytes */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT lo_from_bytea(0, 'existing')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_ULONG, &ref_oid, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	four[0] = (ref_oid >> 24) & 0xff;
	four[1] = (ref_oid >> 16) & 0xff;
	four[2] = (ref_oid >> 8) & 0xff;
	four[3] = ref_oid & 0xff;
	memset(big, 'x', sizeof(big));

	insert("varbinary", "l", SQL_VARBINARY, 0, four, sizeof(four));
	insert("binary", "l", SQL_BINARY, 0, four, sizeof(four));
	insert("varbinary at exec", "l", SQL_VARBINARY, 1, four, sizeof(four));
	insert("varbinary of 300 bytes", "l", SQL_VARBINARY, 0, big,
		   sizeof(big));
	insert("oid varbinary", "o", SQL_VARBINARY, 0, four, sizeof(four));
	insert("oid varbinary at exec", "o", SQL_VARBINARY, 1, four,
		   sizeof(four));
	insert("oid binary at exec", "o", SQL_BINARY, 1, four, sizeof(four));
	insert("oid longvarbinary at exec", "o", SQL_LONGVARBINARY, 1, four,
		   sizeof(four));

	/* Each row must hold a new large object with the bytes it was sent */
	snprintf(sql, sizeof(sql),
			 "SELECT name, CASE WHEN v = %u THEN 'the existing one' "
			 "WHEN v = 0 THEN 'oid 0' "
			 "WHEN lo_get(v) = decode('%02x%02x%02x%02x', 'hex') "
			 "THEN 'the 4 bytes sent' "
			 "WHEN lo_get(v) = decode(repeat('78', 300), 'hex') "
			 "THEN 'the 300 bytes sent' ELSE 'other bytes' END "
			 "FROM (SELECT name, coalesce(l::oid, o) AS v "
			 "FROM lo_ssp_tab) t", (unsigned int) ref_oid,
			 four[0], four[1], four[2], four[3]);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	exec_direct("SELECT lo_unlink(coalesce(l::oid, o)) FROM lo_ssp_tab");
	snprintf(sql, sizeof(sql), "SELECT lo_unlink(%u)",
			 (unsigned int) ref_oid);
	exec_direct(sql);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	test_disconnect();

	return 0;
}
