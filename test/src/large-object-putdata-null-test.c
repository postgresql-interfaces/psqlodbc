/*
 * Test SQLPutData(SQL_NULL_DATA) for a data-at-execution large object
 * parameter, on a statement that stores a large object in other rows.
 *
 * The large object which SQLPutData() writes belongs to one execution
 * of one row of parameters. A row for which the application sends
 * SQL_NULL_DATA must store NULL, not the large object of an earlier row.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define ARRAY_SIZE	3

/*
 * Answer the pending SQL_NEED_DATA for the large object parameter.
 * 'data' is sent with the bound C type, or SQL_NULL_DATA if it is NULL.
 */
static void
put_large_object(HSTMT hstmt, char *data)
{
	SQLRETURN	rc;

	if (data)
		rc = SQLPutData(hstmt, data, strlen(data));
	else
		rc = SQLPutData(hstmt, NULL, SQL_NULL_DATA);
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmt);
}

/*
 * Execute the prepared INSERT once for each of 'nrows' rows of
 * parameters, sending the large objects at execution time.
 */
static void
insert_rows(HSTMT hstmt, int nrows, char **data)
{
	SQLRETURN	rc;
	SQLPOINTER	token;
	int			i;

	rc = SQLExecute(hstmt);
	if (rc != SQL_NEED_DATA)
	{
		print_diag("SQLExecute didn't return SQL_NEED_DATA as expected",
				   SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
	for (i = 0; i < nrows; i++)
	{
		rc = SQLParamData(hstmt, &token);
		if (rc != SQL_NEED_DATA)
		{
			print_diag("SQLParamData didn't ask for the large object",
					   SQL_HANDLE_STMT, hstmt);
			exit(1);
		}
		put_large_object(hstmt, data[i]);
	}
	rc = SQLParamData(hstmt, &token);
	CHECK_STMT_RESULT(rc, "SQLParamData failed (final call)", hstmt);
}

/*
 * 'ctype' is the C type the large object parameter is bound and sent
 * with. For SQL_C_CHAR, 'first' and 'second' hold the data as
 * hexadecimal strings.
 */
static void
do_test(SQLSMALLINT ctype, SQLINTEGER firstid, char *first, char *second)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id[ARRAY_SIZE];
	SQLLEN		id_ind[ARRAY_SIZE];
	SQLLEN		lo_ind[ARRAY_SIZE];
	char	   *data[ARRAY_SIZE];
	char		sql[200];
	int			i;

	printf("large objects and SQL_NULL_DATA as %s...\n",
		   ctype == SQL_C_CHAR ? "SQL_C_CHAR" : "SQL_C_BINARY");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	for (i = 0; i < ARRAY_SIZE; i++)
	{
		id_ind[i] = 0;
		lo_ind[i] = SQL_DATA_AT_EXEC;
	}

	/* Prepare and bind once, for all the executions below */
	rc = SQLPrepare(hstmt,
					(SQLCHAR *) "INSERT INTO lo_null_tab VALUES (?, ?)",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
						  0, 0, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, ctype, SQL_LONGVARBINARY,
						  0, 0, NULL, 0, lo_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	/* NULL, when the statement has not stored a large object */
	id[0] = firstid;
	data[0] = NULL;
	insert_rows(hstmt, 1, data);

	/* NULL, after an execution that stored a large object */
	id[0] = firstid + 1;
	data[0] = first;
	insert_rows(hstmt, 1, data);

	id[0] = firstid + 2;
	data[0] = NULL;
	insert_rows(hstmt, 1, data);

	/* NULL, after a row of the same array that stored a large object */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE,
						(SQLPOINTER) ARRAY_SIZE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	for (i = 0; i < ARRAY_SIZE; i++)
		id[i] = firstid + 3 + i;
	data[0] = first;
	data[1] = NULL;
	data[2] = second;
	insert_rows(hstmt, ARRAY_SIZE, data);

	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Read them back */
	snprintf(sql, sizeof(sql),
			 "SELECT id, encode(lo_get(large_data), 'escape') "
			 "FROM lo_null_tab WHERE id >= %d ORDER BY id",
			 (int) firstid);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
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
					   "CREATE TEMPORARY TABLE lo_null_tab "
					   "(id int4, large_data lo)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	/*
	 * Sent as a hexadecimal string, SQLPutData() decodes the data into
	 * the large object, and must not decode the null indicator.
	 */
	do_test(SQL_C_CHAR, 101, "616C696365", "6361726F6C");	/* alice, carol */
	do_test(SQL_C_BINARY, 201, "alice", "carol");

	/* Clean up */
	test_disconnect();

	return 0;
}
