/*
 * Test a keyset-driven cursor on a table whose children have the columns
 * in another order.
 *
 * A child table, or a partition, may hold the columns of its parent in
 * any order, and an inheritance child may have columns of its own. The
 * rows of the cursor are read again by their keys, and the columns of a
 * row of a child must come back in the order of the cursor's result set.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define	NUM_ROWS	3

static SQLINTEGER	id;
static char			name[32], role[32];
static SQLLEN		id_ind, name_ind, role_ind;

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
create_inherited(HSTMT hstmt)
{
	exec_sql(hstmt, "DROP TABLE IF EXISTS colorder_same, colorder_reordered, "
			 "colorder_wider, colorder_parent");
	exec_sql(hstmt,
			 "CREATE TABLE colorder_parent (id int, name text, role text)");
	/* the same columns, name and role the other way round */
	exec_sql(hstmt,
			 "CREATE TABLE colorder_reordered (id int, role text, name text)");
	exec_sql(hstmt, "ALTER TABLE colorder_reordered INHERIT colorder_parent");
	/* another order again, and a column of its own */
	exec_sql(hstmt, "CREATE TABLE colorder_wider "
			 "(note text, role text, name text, id int)");
	exec_sql(hstmt, "ALTER TABLE colorder_wider INHERIT colorder_parent");
	exec_sql(hstmt, "INSERT INTO colorder_parent (id, name, role) "
			 "VALUES (1, 'alice', 'admin')");
	exec_sql(hstmt, "INSERT INTO colorder_reordered (id, name, role) "
			 "VALUES (2, 'bob', 'member')");
	exec_sql(hstmt, "INSERT INTO colorder_wider (id, name, role, note) "
			 "VALUES (3, 'carol', 'guest', 'a note')");
}

static void
create_partitioned(HSTMT hstmt)
{
	exec_sql(hstmt, "DROP TABLE IF EXISTS colorder_part");
	exec_sql(hstmt, "CREATE TABLE colorder_part (id int, name text, "
			 "role text) PARTITION BY LIST (id)");
	exec_sql(hstmt, "CREATE TABLE colorder_part_1 PARTITION OF "
			 "colorder_part FOR VALUES IN (1)");
	/* a table attached as a partition keeps its own column order */
	exec_sql(hstmt,
			 "CREATE TABLE colorder_part_2 (role text, id int, name text)");
	exec_sql(hstmt, "ALTER TABLE colorder_part ATTACH PARTITION "
			 "colorder_part_2 FOR VALUES IN (2, 3)");
	exec_sql(hstmt, "INSERT INTO colorder_part (id, name, role) VALUES "
			 "(1, 'alice', 'admin'), (2, 'bob', 'member'), "
			 "(3, 'carol', 'guest')");
}

/* a child with the columns in the order of its parent */
static void
create_same_order(HSTMT hstmt)
{
	exec_sql(hstmt, "DROP TABLE IF EXISTS colorder_same, colorder_reordered, "
			 "colorder_wider, colorder_parent");
	exec_sql(hstmt,
			 "CREATE TABLE colorder_parent (id int, name text, role text)");
	exec_sql(hstmt, "CREATE TABLE colorder_same () INHERITS (colorder_parent)");
	exec_sql(hstmt, "INSERT INTO colorder_parent (id, name, role) "
			 "VALUES (1, 'alice', 'admin')");
	exec_sql(hstmt, "INSERT INTO colorder_same (id, name, role) "
			 "VALUES (2, 'bob', 'member'), (3, 'carol', 'guest')");
}

static void
fetch_rows(HSTMT hstmt)
{
	SQLRETURN	rc;
	int			rownum;

	for (rownum = 1; rownum <= NUM_ROWS; rownum++)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, rownum);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		printf("row %d: id=%d name=%s role=%s\n", rownum, (int) id, name,
			   role);
	}
}

static void
test_cursor(HSTMT hstmt, HSTMT hstmt2, void (*create_tables)(HSTMT),
			const char *table, const char *query)
{
	SQLRETURN	rc;
	int			rownum;
	char		sql[200];

	create_tables(hstmt2);

	printf("\nOpening a keyset-driven cursor for %s\n", query);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	fetch_rows(hstmt);

	/* an updated row is read again by its new key */
	printf("Updating the names of rows 2 and 3 through the cursor\n");
	for (rownum = 2; rownum <= NUM_ROWS; rownum++)
	{
		rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, rownum);
		CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
		strcat(name, " updated");
		name_ind = SQL_NTS;
		rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
		CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);
	}
	fetch_rows(hstmt);

	/* the cursor finds the latest versions of the rows by their old keys */
	printf("Another statement changes the roles\n");
	snprintf(sql, sizeof(sql), "UPDATE %s SET role = role || ' changed'",
			 table);
	exec_sql(hstmt2, sql);
	fetch_rows(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Querying the tables again\n");
	snprintf(sql, sizeof(sql), "SELECT tableoid::regclass, id, name, role "
			 "FROM %s ORDER BY id", table);
	rc = SQLExecDirect(hstmt2, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt2);
	print_result(hstmt2);
	rc = SQLFreeStmt(hstmt2, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt2);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT, hstmt2 = SQL_NULL_HSTMT;

	/* the default; with UseDeclareFetch=1 a fetch does not read by key */
	test_connect_ext("UseDeclareFetch=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, name, sizeof(name), &name_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 3, SQL_C_CHAR, role, sizeof(role), &role_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	test_cursor(hstmt, hstmt2, create_inherited, "colorder_parent",
				"SELECT * FROM colorder_parent ORDER BY id");
	/* the select list may refer to the table by its alias */
	test_cursor(hstmt, hstmt2, create_inherited, "colorder_parent",
				"SELECT p.* FROM colorder_parent p ORDER BY id");
	test_cursor(hstmt, hstmt2, create_partitioned, "colorder_part",
				"SELECT * FROM colorder_part ORDER BY id");
	/*
	 * The statement text ends in a comment. The conditions that
	 * positioned_load() adds to read a row again must not become part of
	 * it. The driver reads the rows through the text up to WHERE or ORDER
	 * BY, so the query has neither. A scan of the parent reads its own
	 * rows first and then those of its child, which is id order here.
	 *
	 * This case guards positioned_load() only. If LoadFromKeyset_inh()
	 * puts its conditions inside the comment, it reads the whole table,
	 * but it matches the rows by tableoid and ctid, so the output does
	 * not change.
	 */
	test_cursor(hstmt, hstmt2, create_same_order, "colorder_parent",
				"SELECT * FROM colorder_parent -- comment");

	exec_sql(hstmt2, "DROP TABLE colorder_same, colorder_parent, "
			 "colorder_part");

	test_disconnect();

	return 0;
}
