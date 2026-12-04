/*
 * A binary parameter bound as SQL_VARBINARY whose target column is a large
 * object ("lo" domain over oid) must be stored as a large object, both with
 * data at execution and with a plain bound buffer, when the driver does not
 * use server-side prepare. A bytea target must keep working.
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
 * SQL_C_BINARY / SQL_VARBINARY. With 'at_exec' the data is sent with
 * SQLParamData and SQLPutData in two chunks.
 */
static void
insert_varbinary(HSTMT hstmt, const char *sql, int at_exec)
{
	SQLRETURN	rc;
	SQLLEN		cbParam;
	SQLPOINTER	paramId = NULL;

	printf("%s (%s)\n", sql, at_exec ? "data at execution" : "bound buffer");

	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);

	cbParam = at_exec ? SQL_LEN_DATA_AT_EXEC(PAYLOAD_LEN) : PAYLOAD_LEN;
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_BINARY, SQL_VARBINARY,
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
	CHECK_STMT_RESULT(rc, "insert failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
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
		"CREATE TEMPORARY TABLE varbinlo (id int4, lo_col lo, ba bytea)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (1, ?)", 1);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, lo_col) VALUES (2, ?)", 0);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, ba) VALUES (3, ?)", 1);
	insert_varbinary(hstmt,
		"INSERT INTO varbinlo (id, ba) VALUES (4, ?)", 0);

	/* The expected digest is of the same bytes, built on the server. */
	show(hstmt,
		"SELECT id, octet_length(coalesce(lo_get(lo_col), ba)) AS len, "
		"md5(coalesce(lo_get(lo_col), ba)) = "
		"md5((SELECT string_agg(set_byte('\\x00'::bytea, 0, "
		"(g * 7 + 3) % 256), ''::bytea ORDER BY g) "
		"FROM generate_series(0, 299) g)) AS matches "
		"FROM varbinlo ORDER BY id");

	show(hstmt,
		"SELECT lo_unlink(lo_col) FROM varbinlo WHERE lo_col IS NOT NULL");

	test_disconnect();

	return 0;
}
