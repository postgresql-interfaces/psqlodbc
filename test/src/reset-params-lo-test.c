/*
 * Test that a prepared statement keeps the parameter types that the
 * server described for it while the application drops its parameters
 * and binds them again. Also test that the driver drops those types
 * when another statement text is prepared on the handle.
 *
 * A prepared statement is not described a second time. When its types are
 * lost, or are those of the previous statement, the driver takes the
 * SQL_LONGVARBINARY parameter of an lo column for bytea. It then sends
 * the data in binary format, and the server reads 4 bytes of data as the
 * oid of a large object. The new row then refers to the large object of
 * another row.
 *
 * Here an application stores uploaded files in an lo column, one row per
 * file, with one prepared INSERT. Every file must read back as it was
 * uploaded. That holds for a file whose 4 bytes are the oid of another
 * large object, and for the first and the second file of an upload.
 *
 * Last, a statement that is described and given up at SQL_NEED_DATA must
 * not leave its result description to the next statement on the handle.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* What the application does to the statement between two files */
enum
{
	RESET_PARAMS,
	DESC_COUNT,
	DESC_TYPE,
	COPY_DESC,
	NEW_STATEMENT
};

static char *how_str[] = {
	"parameters dropped with SQLFreeStmt(SQL_RESET_PARAMS)",
	"parameters dropped with SQL_DESC_COUNT of the IPD",
	"parameter changed with SQL_DESC_TYPE of the IPD",
	"parameters replaced with SQLCopyDesc to the IPD",
	"bindings kept, another statement prepared on the handle first"
};

#define INSERT_CONTENT	"INSERT INTO documents (owner, content) VALUES (?, ?)"
#define INSERT_PREVIEW	"INSERT INTO documents (owner, preview) VALUES (?, ?)"

static HSTMT hstmt = SQL_NULL_HSTMT;
static HSTMT hstmt2 = SQL_NULL_HSTMT;
static SQLLEN owner_len = SQL_NTS;

/*
 * The driver keeps the types the server described for the parameters, but
 * the application must not see records in an IPD it has emptied.
 */
static void
check_no_records(SQLHDESC ipd)
{
	SQLRETURN	rc;
	SQLSMALLINT	count = -1;
	SQLSMALLINT	type = 0;

	rc = SQLGetDescField(ipd, 0, SQL_DESC_COUNT, &count, 0, NULL);
	if (!SQL_SUCCEEDED(rc) || 0 != count)
		printf("SQL_DESC_COUNT of the emptied IPD is %d\n", count);
	rc = SQLGetDescField(ipd, 1, SQL_DESC_TYPE, &type, 0, NULL);
	if (SQL_NO_DATA != rc)
		printf("record 1 of the emptied IPD: SQLGetDescField returned %d\n",
			   rc);
}

static void
exec_direct(char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
bind_file(HSTMT h, char *owner, unsigned char *file, SQLLEN *size)
{
	SQLRETURN	rc;

	rc = SQLBindParameter(h, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  64, 0, owner, 0, &owner_len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", h);
	rc = SQLBindParameter(h, 2, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, *size, 0, file, 0, size);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", h);
}

static void
execute_and_close(void)
{
	SQLRETURN	rc;

	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
drop_params(int how)
{
	SQLRETURN	rc = SQL_SUCCESS;
	SQLHDESC	ipd = SQL_NULL_HDESC, ipd2 = SQL_NULL_HDESC;

	if (NEW_STATEMENT == how)
		return;				/* the bindings are kept */
	rc = SQLGetStmtAttr(hstmt, SQL_ATTR_IMP_PARAM_DESC, &ipd, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);
	if (RESET_PARAMS == how)
	{
		rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
		check_no_records(ipd);
		return;
	}

	switch (how)
	{
		case DESC_COUNT:
			rc = SQLSetDescField(ipd, 0, SQL_DESC_COUNT, (SQLPOINTER) 0, 0);
			break;
		case DESC_TYPE:
			rc = SQLSetDescField(ipd, 2, SQL_DESC_TYPE,
								 (SQLPOINTER) SQL_VARBINARY, 0);
			break;
		case COPY_DESC:
			rc = SQLGetStmtAttr(hstmt2, SQL_ATTR_IMP_PARAM_DESC, &ipd2,
								0, NULL);
			CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt2);
			rc = SQLCopyDesc(ipd2, ipd);
			break;
	}
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag(how_str[how], SQL_HANDLE_DESC, ipd);
		exit(1);
	}
	if (DESC_COUNT == how)
		check_no_records(ipd);
}

static void
upload(char *owner, unsigned char *file, SQLLEN size, int nfiles, int how)
{
	SQLRETURN	rc;
	int			i;

	if (NEW_STATEMENT == how)
	{
		/* the parameter of this one is described as bytea */
		rc = SQLPrepare(hstmt, (SQLCHAR *) INSERT_PREVIEW, SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
		bind_file(hstmt, owner, file, &size);
		execute_and_close();
	}

	rc = SQLPrepare(hstmt, (SQLCHAR *) INSERT_CONTENT, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);

	for (i = 0; i < nfiles; i++)
	{
		bind_file(hstmt, owner, file, &size);
		execute_and_close();
		drop_params(how);
	}

	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
read_back(char *owner, unsigned char *file, SQLLEN size, int nfiles)
{
	SQLRETURN	rc;
	unsigned char content[100];
	SQLLEN		len;
	int			i;

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  64, 0, owner, 0, &owner_len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT content FROM documents WHERE owner = ? "
					   "AND content IS NOT NULL ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	for (i = 0; i < nfiles; i++)
	{
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_BINARY, content, sizeof(content), &len);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);

		if (len == size && memcmp(content, file, len) == 0)
			printf("%s's file %d reads back as uploaded\n", owner, i + 1);
		else
			printf("%s's file %d reads back %d other bytes: \"%.*s\"\n",
				   owner, i + 1, (int) len,
				   (int) (len < (SQLLEN) sizeof(content) ?
						  len : (SQLLEN) sizeof(content)), content);
	}

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static SQLUINTEGER
oid_of_document(char *sql)
{
	SQLRETURN	rc;
	SQLUINTEGER	oid;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_ULONG, &oid, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	return oid;
}

/*
 * On a new handle, describe an INSERT that returns a column and give it
 * up at SQL_NEED_DATA, then prepare a query with other columns.
 */
static void
describe_after_abandoned(void)
{
	SQLRETURN	rc;
	HSTMT		h = SQL_NULL_HSTMT;
	SQLLEN		ind = SQL_DATA_AT_EXEC;
	SQLPOINTER	token;
	SQLSMALLINT	ncols, namelen, sqltype, digits, nullable;
	SQLULEN		colsize;
	char		name[64];

	printf("\na described statement given up at SQL_NEED_DATA\n");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &h);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLBindParameter(h, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 1, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", h);
	rc = SQLExecDirect(h, (SQLCHAR *) "INSERT INTO documents (preview) "
					   "VALUES (?) RETURNING id", SQL_NTS);
	if (SQL_NEED_DATA == rc)
		rc = SQLParamData(h, &token);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQL_NEED_DATA expected", SQL_HANDLE_STMT, h);
		exit(1);
	}
	rc = SQLCancel(h);
	CHECK_STMT_RESULT(rc, "SQLCancel failed", h);
	rc = SQLFreeStmt(h, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", h);
	rc = SQLFreeStmt(h, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", h);

	rc = SQLPrepare(h, (SQLCHAR *) "SELECT owner, preview FROM documents",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", h);
	rc = SQLNumResultCols(h, &ncols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", h);
	rc = SQLDescribeCol(h, 1, (SQLCHAR *) name, sizeof(name), &namelen,
						&sqltype, &colsize, &digits, &nullable);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", h);
	printf("the next statement has %d columns, the first is %s\n",
		   (int) ncols, name);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, h);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", h);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	unsigned char alice_file[] = "alice: salary 123456";
	unsigned char mallory_file[4];
	SQLLEN		mallory_size = sizeof(mallory_file);
	SQLUINTEGER	alice_oid;
	int			how;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_direct("CREATE TEMPORARY TABLE documents (id serial PRIMARY KEY, "
				"owner text, preview bytea, content lo)");

	printf("alice uploads 1 file\n");
	upload("alice", alice_file, strlen((char *) alice_file), 1, RESET_PARAMS);

	/*
	 * Mallory would have to guess the oid; large object oids come from a
	 * counter shared by the whole cluster. The server's binary input for
	 * oid reads 4 bytes, big-endian.
	 */
	alice_oid = oid_of_document("SELECT content::oid FROM documents "
								"WHERE owner = 'alice'");
	mallory_file[0] = (alice_oid >> 24) & 0xff;
	mallory_file[1] = (alice_oid >> 16) & 0xff;
	mallory_file[2] = (alice_oid >> 8) & 0xff;
	mallory_file[3] = alice_oid & 0xff;

	/* the statement whose IPD is copied in COPY_DESC, never prepared */
	bind_file(hstmt2, "mallory", mallory_file, &mallory_size);

	printf("mallory uploads 2 files at a time, "
		   "each the oid of alice's file as 4 bytes\n");
	for (how = RESET_PARAMS; how <= NEW_STATEMENT; how++)
	{
		printf("\n%s\n", how_str[how]);
		upload("mallory", mallory_file, mallory_size, 2, how);
		read_back("mallory", mallory_file, mallory_size, 2);
		exec_direct("DELETE FROM documents WHERE owner = 'mallory'");
	}

	describe_after_abandoned();

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
