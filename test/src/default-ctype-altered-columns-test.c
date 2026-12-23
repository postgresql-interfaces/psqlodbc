/*
 * An application binds each column of an updatable cursor as SQL_C_DEFAULT,
 * in a buffer of the octet length the driver reports for it. After another
 * session changes the types of the table's columns, every column must be
 * described with its new type and octet length, and SQLFetch must not
 * store more bytes than that octet length.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define NUM_COLUMNS		2
#define MAX_OCTETS		32
#define GUARD_LENGTH	32
#define GUARD_BYTE		0x5a

static void
describe_bind_and_fetch(const char *when)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	sqltype[NUM_COLUMNS];
	SQLLEN		octets[NUM_COLUMNS];
	SQLLEN		ind[NUM_COLUMNS];
	unsigned char buffer[NUM_COLUMNS][MAX_OCTETS + GUARD_LENGTH];
	int			i, k, written_end;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, quantity FROM default_ctype_altered_columns", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	for (i = 0; i < NUM_COLUMNS; i++)
	{
		rc = SQLDescribeCol(hstmt, (SQLUSMALLINT) (i + 1), NULL, 0, NULL,
							&sqltype[i], NULL, NULL, NULL);
		CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
		rc = SQLColAttribute(hstmt, (SQLUSMALLINT) (i + 1),
							 SQL_DESC_OCTET_LENGTH, NULL, 0, NULL, &octets[i]);
		CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
		if (octets[i] <= 0 || octets[i] > MAX_OCTETS)
		{
			printf("unexpected octet length %ld\n", (long) octets[i]);
			exit(1);
		}

		/* bytes stored past the reported octet length show in the guard */
		memset(buffer[i], GUARD_BYTE, sizeof(buffer[i]));
		rc = SQLBindCol(hstmt, (SQLUSMALLINT) (i + 1), SQL_C_DEFAULT,
						buffer[i], octets[i], &ind[i]);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	}

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	for (i = 0; i < NUM_COLUMNS; i++)
	{
		written_end = (int) octets[i];
		for (k = written_end; k < sizeof(buffer[i]); k++)
			if (buffer[i][k] != GUARD_BYTE)
				written_end = k + 1;

		printf("%s: column %d: %s, octet length %ld, bytes after the buffer: ",
			   when, i + 1, datatype_str(sqltype[i]), (long) octets[i]);
		if (written_end == octets[i])
			printf("untouched");
		else
		{
			printf("overwritten with ");
			for (k = (int) octets[i]; k < written_end; k++)
				printf("%02x", buffer[i][k]);
		}
		printf("\n");
	}

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * The table's owner changes the columns from a session of their own. Two
 * columns, because the driver gets the first one it describes right.
 */
static void
alter_columns_from_another_session(void)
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
	rc = SQLExecDirect(hstmt2, (SQLCHAR *)
		"ALTER TABLE default_ctype_altered_columns "
		"ALTER COLUMN id TYPE uuid "
		"USING '11111111-2222-3333-4444-555555555555', "
		"ALTER COLUMN quantity TYPE uuid "
		"USING '41414141-4242-4343-4444-444444444444'", SQL_NTS);
	CHECK_STMT_RESULT(rc, "ALTER TABLE failed", hstmt2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE IF EXISTS default_ctype_altered_columns", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TABLE default_ctype_altered_columns (id int4, quantity int4)",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO default_ctype_altered_columns VALUES (7, 12)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);

	describe_bind_and_fetch("before ALTER TABLE");
	alter_columns_from_another_session();
	describe_bind_and_fetch("after ALTER TABLE");

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"DROP TABLE default_ctype_altered_columns", SQL_NTS);
	CHECK_STMT_RESULT(rc, "DROP TABLE failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	test_disconnect();
	return 0;
}
