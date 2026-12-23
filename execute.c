/*-------
 * Module:			execute.c
 *
 * Description:		This module contains routines related to
 *					preparing and executing an SQL statement.
 *
 * Classes:			n/a
 *
 * API functions:	SQLPrepare, SQLExecute, SQLExecDirect, SQLTransact,
 *					SQLCancel, SQLNativeSql, SQLParamData, SQLPutData
 *
 * Comments:		See "readme.txt" for copyright and license information.
 *-------
 */

#include "psqlodbc.h"
#include "misc.h"

#include <stdio.h>
#include <string.h>

#ifndef	WIN32
#include <ctype.h>
#endif /* WIN32 */

#include "environ.h"
#include "connection.h"
#include "statement.h"
#include "qresult.h"
#include "convert.h"
#include "bind.h"
#include "pgtypes.h"
#include "lobj.h"
#include "pgapifunc.h"

#include "secure_sscanf.h"

/** 
 * @brief Perform a Prepare on the SQL statement 
 * 
 * @param hstmt		Handle to the statement
 * @param szSqlStr	SQL statement
 * @param cbSqlStr	Length of the SQL statement
 * 
 */
RETCODE		SQL_API
PGAPI_Prepare(HSTMT hstmt,
			  const SQLCHAR * szSqlStr,
			  SQLINTEGER cbSqlStr)
{
	CSTR func = "PGAPI_Prepare";
	StatementClass *self = (StatementClass *) hstmt;
	RETCODE	retval = SQL_SUCCESS;
	BOOL	prepared;
	SQLSMALLINT	*described_ctype;
	int		described_ctype_count;

	MYLOG(0, "entering...\n");

#define	return	DONT_CALL_RETURN_FROM_HERE???
	/* StartRollbackState(self); */

	/*
	 * According to the ODBC specs it is valid to call SQLPrepare multiple
	 * times. In that case, the bound SQL statement is replaced by the new
	 * one
	 */

	prepared = self->prepared;
	SC_set_prepared(self, NOT_YET_PREPARED);
	switch (self->status)
	{
		case STMT_DESCRIBED:
			MYLOG(0, "**** STMT_DESCRIBED, recycle\n");
			SC_recycle_statement(self); /* recycle the statement, but do
										 * not remove parameter bindings */
			break;

		case STMT_FINISHED:
			MYLOG(0, "**** STMT_FINISHED, recycle\n");
			SC_recycle_statement(self); /* recycle the statement, but do
										 * not remove parameter bindings */
			break;

		case STMT_ALLOCATED:
			MYLOG(0, "**** STMT_ALLOCATED, copy\n");
			self->status = STMT_READY;
			break;

		case STMT_READY:
			MYLOG(0, "**** STMT_READY, change SQL\n");
			if (NOT_YET_PREPARED != prepared)
				SC_recycle_statement(self); /* recycle the statement */
			break;

		case STMT_EXECUTING:
			MYLOG(0, "**** STMT_EXECUTING, error!\n");

			SC_set_error(self, STMT_SEQUENCE_ERROR, "PGAPI_Prepare(): The handle does not point to a statement that is ready to be executed", func);

			retval = SQL_ERROR;
			goto cleanup;

		default:
			SC_set_error(self, STMT_INTERNAL_ERROR, "An Internal Error has occurred -- Unknown statement status.", func);
			retval = SQL_ERROR;
			goto cleanup;
	}

	described_ctype = SC_take_described_ctype(self, szSqlStr, cbSqlStr,
			&described_ctype_count);
	SC_initialize_stmts(self, TRUE);
	SC_put_described_ctype(self, described_ctype, described_ctype_count);

	if (!szSqlStr)
	{
		SC_set_error(self, STMT_NO_MEMORY_ERROR, "the query is NULL", func);
		retval = SQL_ERROR;
		goto cleanup;
	}
	if (!szSqlStr[0])
		self->statement = strdup("");
	else
		self->statement = make_string(szSqlStr, cbSqlStr, NULL, 0);
	if (!self->statement)
	{
		SC_set_error(self, STMT_NO_MEMORY_ERROR, "No memory available to store statement", func);
		retval = SQL_ERROR;
		goto cleanup;
	}

	self->prepare = PREPARE_STATEMENT;
	self->statement_type = statement_type(self->statement);

	/* Check if connection is onlyread (only selects are allowed) */
	if (CC_is_onlyread(SC_get_conn(self)) && STMT_UPDATE(self))
	{
		SC_set_error(self, STMT_EXEC_ERROR, "Connection is readonly, only select statements are allowed.", func);
		retval = SQL_ERROR;
		goto cleanup;
	}

cleanup:
#undef	return
MYLOG(DETAIL_LOG_LEVEL, "leaving %d\n", retval);
	return retval;
}


/** 
 * 	Performs the equivalent of SQLPrepare, followed by SQLExecute. 
 *	@param hstmt		Handle to the statement
 *	@param szSqlStr		SQL statement
 *	@param cbSqlStr	Length of the SQL statement
 *	@param flag			Flags to control the execution of the statement
 * 
*/
RETCODE		SQL_API
PGAPI_ExecDirect(HSTMT hstmt,
				 const SQLCHAR * szSqlStr,
				 SQLINTEGER cbSqlStr,
				 UWORD flag)
{
	StatementClass *stmt = (StatementClass *) hstmt;
	RETCODE		result;
	CSTR func = "PGAPI_ExecDirect";
	const ConnectionClass	*conn = SC_get_conn(stmt);
	SQLSMALLINT	*described_ctype;
	int		described_ctype_count;

	MYLOG(0, "entering...%x\n", flag);

	described_ctype = SC_take_described_ctype(stmt, szSqlStr, cbSqlStr,
			&described_ctype_count);
	result = SC_initialize_and_recycle(stmt);
	SC_put_described_ctype(stmt, described_ctype, described_ctype_count);
	if (SQL_SUCCESS != result)
		return result;
	/*
	 * A new statement starts at the first parameter row, as in
	 * SQLExecute(). It must not continue a parameter-array execution that
	 * was given up half-way, or PGAPI_Execute() takes it for the tail of
	 * that batch and sends the batch's rows instead of this statement.
	 */
	stmt->exec_current_row = -1;

	/*
	 * keep a copy of the un-parametrized statement, in case they try to
	 * execute this statement again
	 */
	stmt->statement = make_string(szSqlStr, cbSqlStr, NULL, 0);
MYLOG(DETAIL_LOG_LEVEL, "a2\n");
	if (!stmt->statement)
	{
		SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "No memory available to store statement", func);
		return SQL_ERROR;
	}

	MYLOG(0, "**** hstmt=%p, statement='%s'\n", hstmt, stmt->statement);

	if (0 != (flag & PODBC_WITH_HOLD))
		SC_set_with_hold(stmt);
	if (0 != (flag & PODBC_RDONLY))
		SC_set_readonly(stmt);

	/*
	 * If an SQLPrepare was performed prior to this, but was left in the
	 * described state because an error occurred prior to SQLExecute then
	 * set the statement to finished so it can be recycled.
	 */
	if (stmt->status == STMT_DESCRIBED)
		stmt->status = STMT_FINISHED;

	stmt->statement_type = statement_type(stmt->statement);

	/* Check if connection is onlyread (only selects are allowed) */
	if (CC_is_onlyread(conn) && STMT_UPDATE(stmt))
	{
		SC_set_error(stmt, STMT_EXEC_ERROR, "Connection is readonly, only select statements are allowed.", func);
		return SQL_ERROR;
	}

	MYLOG(0, "calling PGAPI_Execute...\n");

	result = PGAPI_Execute(hstmt, flag);

	MYLOG(0, "leaving %hd\n", result);
	return result;
}

static int
inquireHowToPrepare(const StatementClass *stmt)
{
	ConnectionClass	*conn;
	ConnInfo	*ci;
	int		ret = 0;

	conn = SC_get_conn(stmt);
	ci = &(conn->connInfo);
	if (!stmt->use_server_side_prepare)
	{
		/* Do prepare operations by the driver itself */
		return PREPARE_BY_THE_DRIVER;
	}
	if (NOT_YET_PREPARED == stmt->prepared)
	{
		SQLSMALLINT	num_params;

		if (STMT_TYPE_DECLARE == stmt->statement_type &&
		    PG_VERSION_LT(conn, 8.0))
		{
			return PREPARE_BY_THE_DRIVER;
		}
		if (stmt->multi_statement < 0)
			PGAPI_NumParams((StatementClass *) stmt, &num_params);
		if (stmt->multi_statement > 0)
		{
			/*
			 * divide the query into multiple commands and apply V3 parse
			 * requests for each of them
			 */
			ret = PARSE_REQ_FOR_INFO;
		}
		else
		{
			if (SC_may_use_cursor(stmt))
			{
				if (ci->drivers.use_declarefetch)
					return PARSE_REQ_FOR_INFO;
				else if (SQL_CURSOR_FORWARD_ONLY != stmt->options.cursor_type)
					ret = PARSE_REQ_FOR_INFO;
				else
					ret = PARSE_TO_EXEC_ONCE;
			}
			else
				ret = PARSE_TO_EXEC_ONCE;
		}
	}
	if (SC_is_prepare_statement(stmt) && (PARSE_TO_EXEC_ONCE == ret))
		ret = NAMED_PARSE_REQUEST;

	return ret;
}

int
decideHowToPrepare(StatementClass *stmt, BOOL force)
{
	int	method = SC_get_prepare_method(stmt);

	if (0 != method) /* a method was already determined */
		return method;
	switch (stmt->prepare)
	{
		case NON_PREPARE_STATEMENT: /* not a prepare statement */
			if (!force)
				return method;
			break;
	}
	method = inquireHowToPrepare(stmt);
	stmt->prepare |= method;
	if (PREPARE_BY_THE_DRIVER == method)
		stmt->discard_output_params = 1;
	return method;
}

/* dont/should/can send Parse request ? */
enum {
	 doNothing = 0
	,allowParse
	,preferParse
	,shouldParse
	,usingCommand
};

#define	ONESHOT_CALL_PARSE		allowParse
#define	NOPARAM_ONESHOT_CALL_PARSE	doNothing

/*
 * With checkOnly, *loDescribeOnly (if not NULL) is set to TRUE when the
 * only reason to return shouldParse is a SQL_BINARY or SQL_VARBINARY
 * parameter whose target may be a large object. Otherwise it is FALSE.
 */
static
int HowToPrepareBeforeExec(StatementClass *stmt, BOOL checkOnly,
						   BOOL *loDescribeOnly)
{
	SQLSMALLINT	num_params = stmt->num_params;
	ConnectionClass	*conn = SC_get_conn(stmt);
	ConnInfo *ci = &(conn->connInfo);
	int		nCallParse = doNothing, how_to_prepare = 0;
	BOOL		bNeedsTrans = FALSE;
	BOOL		loDescribe = FALSE;

	if (loDescribeOnly)
		*loDescribeOnly = FALSE;
	if (num_params < 0)
		PGAPI_NumParams(stmt, &num_params);
	how_to_prepare = decideHowToPrepare(stmt, checkOnly);
	if (checkOnly)
	{
		if (num_params <= 0)
			return doNothing;
	}
	else
	{
		switch (how_to_prepare)
		{
			case NAMED_PARSE_REQUEST:
				return shouldParse;
			case PARSE_TO_EXEC_ONCE:
				switch (stmt->prepared)
				{
					case PREPARED_TEMPORARILY:
						nCallParse = preferParse;
						break;
					default:
						if (num_params <= 0)
							nCallParse = NOPARAM_ONESHOT_CALL_PARSE;
						else
							nCallParse = ONESHOT_CALL_PARSE;
				}
				break;
			default:
				return doNothing;
		}
	}

	if (num_params > 0)
	{
		int	param_number = -1;
		ParameterInfoClass *apara;
		ParameterImplClass *ipara;
		OID	pgtype;

		while (TRUE)
		{
			SC_param_next(stmt, &param_number, &apara, &ipara);
			if (!ipara || !apara)
				break;
			pgtype = PIC_get_pgtype(*ipara);
			if (checkOnly)
			{
				switch (ipara->SQLType)
				{
					case SQL_LONGVARBINARY:
						if (0 == pgtype)
						{
							if (ci->bytea_as_longvarbinary &&
							    0 != conn->lobj_type)
								nCallParse = shouldParse;
						}
						break;
					case SQL_BINARY:
					case SQL_VARBINARY:
						/*
						 * SQL_BINARY and SQL_VARBINARY map to bytea for
						 * every value of ByteaAsLongVarBinary. Only the
						 * server can tell that the target is a large
						 * object, so the statement is described to find
						 * that out.
						 *
						 * NAMED_PARSE_REQUEST (a statement prepared on the
						 * server) is described in any transaction state.
						 * Its plan takes the parameter's type from the
						 * target. A value sent as binary bytea to an lo
						 * plan is read as an oid when it has 4 bytes. The
						 * describe sends the same Parse that the execution
						 * sends without the describe. So the describe does
						 * not change the plan, and it does not add an
						 * error.
						 *
						 * PARSE_TO_EXEC_ONCE (a statement that runs once
						 * with server-side prepare) is not described. Its
						 * execution sends the parameter as $1::bytea. A
						 * describe sends a Parse of the statement without
						 * that cast. The server may then infer another
						 * type, such as text for "SELECT ?".
						 *
						 * PREPARE_BY_THE_DRIVER is described only when a
						 * rejected Parse cannot abort a transaction. The
						 * server rejects the Parse of some statements, such
						 * as "SELECT ? IS NULL". Inside a transaction that
						 * error aborts the transaction, unless the
						 * statement has statement-level rollback
						 * (SC_is_rb_stmt()). With autocommit off, the
						 * describe opens a transaction when one is not open
						 * (CC_loves_visible_trans()). So without
						 * statement-level rollback, describe only when a
						 * transaction is not open and the describe does not
						 * open one. A multi-command query is not described.
						 * After a rejected Parse, PGAPI_Execute() runs the
						 * statement undescribed. For a multi-command query
						 * that would run its other commands although the
						 * describe failed.
						 */
						if (0 != pgtype || conn->lobj_type <= 0)
							break;
						if (NAMED_PARSE_REQUEST == how_to_prepare)
							nCallParse = shouldParse;
						else if (PREPARE_BY_THE_DRIVER == how_to_prepare &&
						    0 == stmt->multi_statement &&
						    (SC_is_rb_stmt(stmt) ||
						     (!CC_is_in_trans(conn) &&
						      !CC_loves_visible_trans(conn))))
							loDescribe = TRUE;
						break;
					case SQL_CHAR:
						if (ci->cvt_null_date_string)
							nCallParse = shouldParse;
						break;
					case SQL_VARCHAR:
						if (ci->drivers.bools_as_char &&
						    PG_WIDTH_OF_BOOLS_AS_CHAR == ipara->column_size)
							nCallParse = shouldParse;
						break;
				}
			}
			else
			{
				BOOL	bBytea = FALSE;

				switch (ipara->SQLType)
				{
					case SQL_LONGVARBINARY:
						if (conn->lobj_type == pgtype || PG_TYPE_OID == pgtype)
							bNeedsTrans = TRUE;
						else if (PG_TYPE_BYTEA == pgtype)
							bBytea = TRUE;
						else if (0 == pgtype)
						{
							if (ci->bytea_as_longvarbinary)
								bBytea = TRUE;
							else
								bNeedsTrans = TRUE;
						}
						if (bBytea)
							if (nCallParse < preferParse)
								nCallParse = preferParse;
						break;
				}
			}
		}
	}
	if (loDescribe)
	{
		if (loDescribeOnly && shouldParse != nCallParse)
			*loDescribeOnly = TRUE;
		nCallParse = shouldParse;
	}
	if (bNeedsTrans &&
	    PARSE_TO_EXEC_ONCE == how_to_prepare)
	{
		if (!CC_is_in_trans(conn) && CC_does_autocommit(conn))
			nCallParse = doNothing;
	}
	return nCallParse;
}

/**
 * 	Generate a name for the SVP (Savepoint) for the given
 * 	connection.
 *
 * 	@param	conn	The connection.
 * 	@param	wrk	The buffer to store the name in.
 * 	@param	wrksize	The size of the buffer.
 * 	@return		The name of the Savepoint.
 */
static
const char *GetSvpName(const ConnectionClass *conn, char *wrk, int wrksize)
{
	/*
	 * Savepoint names are private to the connection, so a fixed name is
	 * enough.  Don't put the address of conn in it: it would go to the
	 * server.
	 */
	strncpy_null(wrk, "_EXEC_SVP", wrksize);
	return wrk;
}

/*
 *	The execution after all parameters were resolved.
 */

#define INVALID_EXPBUFFER	PQExpBufferDataBroken(stmt->stmt_deferred)
#define VALID_EXPBUFFER	(!PQExpBufferDataBroken(stmt->stmt_deferred))

static
void param_status_batch_update(IPDFields *ipdopts, RETCODE retval, SQLLEN target_row, int count_of_deffered)
{
	int i, j;
	if (NULL != ipdopts->param_status_ptr)
	{
		for (i = target_row, j = 0; i >= 0 && j <= count_of_deffered; i--)
		{
			if (SQL_PARAM_UNUSED != ipdopts->param_status_ptr[i])
			{
				ipdopts->param_status_ptr[i] = retval;
				j++;
			}
		}
	}
}

/*
 *	Add one parameter row's statement text to the deferred batch.
 *
 *	The rows of an INSERT that ends with a single VALUES tuple fold into one
 *	multi-row INSERT, which the server parses and plans once instead of once
 *	per row. Any other statement, and any row whose text does not repeat the
 *	first row's text up to the tuple, becomes a statement of its own,
 *	separated from the row before it by ';'.
 *
 *	The caller has checked that the buffer is usable.
 */
static void
append_deferred_row(StatementClass *stmt, const char *stmt_with_params)
{
	PQExpBuffer	buf = &stmt->stmt_deferred;

	if (!buf->data[0])
	{
		if (stmt->values_tuple_pos >= 0)
		{
			/*
			 * Keep the text through the end of the tuple only. What
			 * follows is white space and at most the ';' that ends the
			 * statement, and the folded INSERT is the whole query.
			 */
			appendBinaryPQExpBuffer(buf, stmt_with_params,
						(size_t) stmt->values_tuple_end);
			stmt->deferred_fold_pos = stmt->values_tuple_pos;
		}
		else
		{
			appendPQExpBufferStr(buf, stmt_with_params);
			stmt->deferred_fold_pos = -1;
		}
		return;
	}

	if (stmt->deferred_fold_pos >= 0 &&
	    stmt->values_tuple_pos == stmt->deferred_fold_pos &&
	    memcmp(buf->data, stmt_with_params,
		   (size_t) stmt->deferred_fold_pos) == 0)
	{
		appendPQExpBufferChar(buf, ',');
		appendBinaryPQExpBuffer(buf,
					stmt_with_params + stmt->values_tuple_pos,
					(size_t) (stmt->values_tuple_end -
						  stmt->values_tuple_pos));
		return;
	}

	/*
	 * This row belongs to another statement, so it and every row behind it
	 * in this batch stands on its own. The line feed in front of the
	 * separator keeps a trailing -- comment of the statement before it
	 * from swallowing the ';' and the next statement.
	 */
	stmt->deferred_fold_pos = -1;
	appendPQExpBufferStr(buf, "\n;");
	appendPQExpBufferStr(buf, stmt_with_params);
}

static
RETCODE	Exec_with_parameters_resolved(StatementClass *stmt, EXEC_TYPE exec_type, BOOL *exec_end)
{
	CSTR func = "Exec_with_parameters_resolved";
	RETCODE		retval;
	SQLLEN		start_row, end_row;
	SQLINTEGER	cursor_type, scroll_concurrency;
	ConnectionClass	*conn;
	QResultClass	*res;
	APDFields	*apdopts;
	IPDFields	*ipdopts;
	BOOL		prepare_before_exec = FALSE;
	char *stmt_with_params;
	SQLLEN		status_row = stmt->exec_current_row;
	int		count_of_deferred;

	*exec_end = FALSE;
	conn = SC_get_conn(stmt);
	MYLOG(0, "copying statement params: trans_status=%d, len=" FORMAT_SIZE_T ", stmt='%s'\n", conn->transact_status, strlen(stmt->statement), stmt->statement);

#define	return	DONT_CALL_RETURN_FROM_HERE???
#define	RETURN(code)	{ retval = code; goto cleanup; }
	ENTER_CONN_CS(conn);
	/* save the cursor's info before the execution */
	cursor_type = stmt->options.cursor_type;
	scroll_concurrency = stmt->options.scroll_concurrency;
	/* Prepare the statement if possible at backend side */
	if (HowToPrepareBeforeExec(stmt, FALSE, NULL) >= allowParse)
		prepare_before_exec = TRUE;

MYLOG(DETAIL_LOG_LEVEL, "prepare_before_exec=%d srv=%d\n", prepare_before_exec, stmt->use_server_side_prepare);
	/* Create the statement with parameters substituted. */
	stmt_with_params = stmt->stmt_with_params;
	if (LAST_EXEC == exec_type)
	{
		if (NULL != stmt_with_params)
		{
			free(stmt_with_params);
			stmt_with_params = stmt->stmt_with_params = NULL;
		}
		if (INVALID_EXPBUFFER ||
		    !stmt->stmt_deferred.data[0])
			RETURN(SQL_SUCCESS);
	}
	else
	{
		retval = copy_statement_with_parameters(stmt, prepare_before_exec);
		stmt->current_exec_param = -1;
		if (retval != SQL_SUCCESS)
		{
			stmt->exec_current_row = -1;
			*exec_end = TRUE;
			RETURN(retval) /* error msg is passed from the above */
		}
		stmt_with_params = stmt->stmt_with_params;
		if (!stmt_with_params) // Extended Protocol
			exec_type = DIRECT_EXEC;
	}

	MYLOG(0, "   stmt_with_params = '%s'\n", stmt->stmt_with_params);

	/*
	 *	The real execution.
	 */
MYLOG(0, "about to begin SC_execute exec_type=%d\n", exec_type);
	ipdopts = SC_get_IPDF(stmt);
	apdopts = SC_get_APDF(stmt);
	if (start_row = stmt->exec_start_row, start_row < 0)
		start_row = 0;
	if (end_row = stmt->exec_end_row, end_row < 0)
	{
		end_row = (SQLINTEGER) apdopts->paramset_size - 1;
		if (end_row < 0)
			end_row = 0;
	}
	if (LAST_EXEC == exec_type &&
	    NULL != ipdopts->param_status_ptr)
	{
		int i;
		for (i = end_row; i >= start_row; i--)
		{
			if (SQL_PARAM_UNUSED != ipdopts->param_status_ptr[i])
			{
				status_row = i;
				break;
			}
		}
	}
	count_of_deferred = stmt->count_of_deffered;
	if (DIRECT_EXEC == exec_type)
	{
		retval = SC_execute(stmt);
		stmt->count_of_deffered = 0;
	}
	else if (DEFFERED_EXEC == exec_type &&
		 stmt->exec_current_row < end_row &&
		 stmt->count_of_deffered + 1 < stmt->batch_size &&
		 stmt->stmt_deferred.len + (stmt_with_params ?
			strlen(stmt_with_params) + 2 : 0) <
		 MAX_CONVERTED_STATEMENT_SIZE)
	{
		if (INVALID_EXPBUFFER)
			initPQExpBuffer(&stmt->stmt_deferred);
		if (INVALID_EXPBUFFER)
		{
			retval = SQL_ERROR;
			SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "Out of memory", __FUNCTION__); 
		}
		else
		{
			if (NULL != stmt_with_params)
				append_deferred_row(stmt, stmt_with_params);
			if (NULL != ipdopts->param_status_ptr)
				ipdopts->param_status_ptr[stmt->exec_current_row] = SQL_PARAM_SUCCESS; // set without exec
			stmt->count_of_deffered++;
			stmt->exec_current_row++;
			RETURN(SQL_SUCCESS);
		}
	}
	else
	{
		retval = SQL_SUCCESS;
		if (VALID_EXPBUFFER && NULL != stmt_with_params &&
		    stmt->stmt_deferred.data[0] &&
		    stmt->stmt_deferred.len + strlen(stmt_with_params) + 2 >=
		    MAX_CONVERTED_STATEMENT_SIZE)
		{
			/*
			 * The queued statements and this row's together would pass
			 * the largest query message the server takes. Send the
			 * queue on its own, and this row after it.
			 */
			stmt->stmt_with_params = stmt->stmt_deferred.data;
			retval = SC_execute(stmt);
			stmt->stmt_with_params = stmt_with_params;
			resetPQExpBuffer(&stmt->stmt_deferred);
			stmt->deferred_fold_pos = -1;
		}
		if (SQL_ERROR != retval)
		{
			if (VALID_EXPBUFFER)
			{
				if (NULL != stmt_with_params)
					append_deferred_row(stmt, stmt_with_params);
				stmt->stmt_with_params = stmt->stmt_deferred.data;
			}
			retval = SC_execute(stmt);
			stmt->stmt_with_params = stmt_with_params;
		}
		stmt->count_of_deffered = 0;
		if (VALID_EXPBUFFER)
		{
			resetPQExpBuffer(&stmt->stmt_deferred);
			stmt->deferred_fold_pos = -1;
		}
	}
	if (retval == SQL_ERROR)
	{
MYLOG(0, "count_of_deferred=%d\n", count_of_deferred);
		param_status_batch_update(ipdopts, SQL_PARAM_ERROR, stmt->exec_current_row, count_of_deferred);
		stmt->exec_current_row = -1;
		*exec_end = TRUE;
		RETURN(retval)
	}
	/*
	 * The result of a keyset driven cursor (columns info of the 1st
	 * query, keyset of the 2nd) has already been arranged by
	 * SC_execute(); a second pass here would take any further result
	 * for the keyset and drop the real one.
	 */
	res = SC_get_Result(stmt);
	ipdopts = SC_get_IPDF(stmt);
	if (ipdopts->param_status_ptr)
	{
		switch (retval)
		{
			case SQL_SUCCESS:
				ipdopts->param_status_ptr[status_row] = SQL_PARAM_SUCCESS;
				break;
			case SQL_SUCCESS_WITH_INFO:
MYLOG(0, "count_of_deffered=%d has_notice=%d\n", count_of_deferred, stmt->has_notice);
				param_status_batch_update(ipdopts, (count_of_deferred > 0 && !stmt->has_notice) ? SQL_PARAM_SUCCESS : SQL_PARAM_SUCCESS_WITH_INFO, status_row, count_of_deferred);
				break;
			default:
				param_status_batch_update(ipdopts, SQL_PARAM_ERROR, status_row, count_of_deferred);
				break;
		}
	}
	stmt->has_notice = 0;
	if (stmt->exec_current_row >= end_row)
	{
		*exec_end = TRUE;
		stmt->exec_current_row = -1;
	}
	else
		stmt->exec_current_row++;
	if (res)
	{
		EnvironmentClass *env = (EnvironmentClass *) CC_get_env(conn);
		const char *cmd = QR_get_command(res);

		if (retval == SQL_SUCCESS &&
		    NULL != cmd &&
		    start_row >= end_row &&
		    NULL != env &&
		    EN_is_odbc3(env))
		{
			int	count;
			int	status = 0;

			if (secure_sscanf(cmd, &status, "UPDATE %d", ARG_INT(&count)) == 1)
				;
			else if (secure_sscanf(cmd, &status, "DELETE %d", ARG_INT(&count)) == 1)
				;
			else
				count = -1;
			if (0 == count)
				retval = SQL_NO_DATA;
		}
		stmt->diag_row_count = res->recent_processed_row_count;
	}
	/*
	 *	The cursor's info was changed ?
	 */
	if (retval == SQL_SUCCESS &&
	    (stmt->options.cursor_type != cursor_type ||
	     stmt->options.scroll_concurrency != scroll_concurrency))
	{
		SC_set_error(stmt, STMT_OPTION_VALUE_CHANGED, "cursor updatability changed", func);
		retval = SQL_SUCCESS_WITH_INFO;
	}

cleanup:
#undef	RETURN
#undef	return
	LEAVE_CONN_CS(conn);
	return retval;
}

/**
 * @param[in] stmt 
 * @return
 *		1: transaction rollback
 *		2: statement rollback
 */
int
StartRollbackState(StatementClass *stmt)
{
	int			ret;
	ConnectionClass	*conn;
	ConnInfo	*ci = NULL;

MYLOG(DETAIL_LOG_LEVEL, "entering %p->external=%d\n", stmt, stmt->external);
	conn = SC_get_conn(stmt);
	if (conn)
		ci = &conn->connInfo;

	if (!ci || ci->rollback_on_error < 0) /* default */
	{
		/* server version greater than or equal to 8.0 ?*/
		if (conn && PG_VERSION_GE(conn, 8.0))
			ret = 2; /* statement rollback */
		else
			ret = 1; /* transaction rollback */
	}
	else
	{
		ret = ci->rollback_on_error;
		if (2 == ret && PG_VERSION_LT(conn, 8.0))
			ret = 1;
	}

	stmt->in_rb_call = TRUE;
	switch (ret)
	{
		case 1:
			SC_start_tc_stmt(stmt);
			break;
		case 2:
			SC_start_rb_stmt(stmt);
			break;
	}
	return	ret;
}

/**
 * @param[in] *conn
 * @param[in] type
 * 	INTERNAL_SAVEPOINT_OPERATION or INTERNAL_ROLLBACK_OPERATION
 * 	if type is INTERNAL_SAVEPOINT_OPERATION and conn->internal_svp is FALSE
 * 	then the command is "SAVEPOINT" instead of "RELEASE SAVEPOINT"
 *  if type is INTERNAL_ROLLBACK_OPERATION and conn->internal_svp is FALSE
 * 	then the command is "ROLLBACK" instead of "ROLLBACK TO SAVEPOINT"
 * @param[out] *cmd
 * 	buffer to hold command to be sent
 * @param[in] buflen
 * @return less than zero if an error or number of characters in command
 * 
 */
int
GenerateSvpCommand(ConnectionClass *conn, int type, char *cmd, int buflen)
{
	char esavepoint[50];
	int	rtn = -1;

	cmd[0] = '\0';
	switch (type)
	{
		case INTERNAL_SAVEPOINT_OPERATION:	/* savepoint */
#ifdef	_RELEASE_INTERNAL_SAVEPOINT
			if (conn->internal_svp)
				rtn = snprintf(cmd, buflen, "RELEASE %s;", GetSvpName(conn, esavepoint, sizeof(esavepoint)));
#endif /* _RELEASE_INTERNAL_SAVEPOINT */
			rtn = snprintfcat(cmd, buflen, "SAVEPOINT %s", GetSvpName(conn, esavepoint, sizeof(esavepoint)));
			break;
		case INTERNAL_ROLLBACK_OPERATION: /* rollback */
			if (conn->internal_svp)
				rtn = snprintf(cmd, buflen, "ROLLBACK TO %s", GetSvpName(conn, esavepoint, sizeof(esavepoint)));
			else
				rtn = snprintf(cmd, buflen, "ROLLBACK");

			break;
	}

	return rtn;
}

/*
 *	Must be in a transaction or the subsequent execution
 *	invokes a transaction.
 */
RETCODE
SetStatementSvp(StatementClass *stmt, unsigned int option)
{
	CSTR	func = "SetStatementSvp";
	char	cmd[128];
	ConnectionClass	*conn = SC_get_conn(stmt);
	StatementClass	*lstmt;
	QResultClass *res;
	RETCODE	ret = SQL_SUCCESS_WITH_INFO;

	if (NULL == conn->pqconn)
	{
		SC_set_error(stmt, STMT_COMMUNICATION_ERROR, "The connection has been lost", __FUNCTION__);
		return SQL_ERROR;
	}
	if (CC_is_in_error_trans(conn))
		return ret;

	/*
	 * Statements the driver allocates for its own queries (the catalog
	 * functions, the column info of updatable cursors) never pass through
	 * StartRollbackState(), which only the SQL* entry points call on the
	 * application's statement.  Give them the rollback mode of the
	 * connection here, otherwise no SAVEPOINT is set in front of their
	 * query and DiscardStatementSvp() can only roll back the whole
	 * transaction when the call fails.
	 */
	if (!stmt->external && !SC_is_rb_stmt(stmt) && !SC_is_tc_stmt(stmt))
		StartRollbackState(stmt);

	/*
	 * Take the connection lock here. It stays held until
	 * DiscardStatementSvp() ends the call that owns the rollback state that
	 * this function sets in the connection.
	 *
	 * stmt can be a statement that the driver allocates for its own query
	 * during a call on another statement. That other statement is the
	 * rb_owner of stmt. While the rb_owner is in a call (in_rb_call), the
	 * lock is recorded in the rb_owner (lock_CC_for_rb), not in stmt. If it
	 * were recorded in stmt, freeing stmt would release the lock while the
	 * rollback state belongs to the call. A statement on another thread
	 * could then run during the call.
	 *
	 * Some calls use an internal statement but do not end in
	 * DiscardStatementSvp(), such as SQLGetDescField() on the IRD with
	 * Parse=1. in_rb_call of the rb_owner is FALSE in such a call. In that
	 * case the lock must not be recorded in the rb_owner: the call would
	 * return with the lock held and block every other thread on the
	 * connection. The lock is recorded in stmt instead, and stmt releases
	 * the lock when stmt is freed.
	 */
	for (lstmt = stmt; lstmt->rb_owner; lstmt = lstmt->rb_owner)
		;
	if (!lstmt->in_rb_call)
		lstmt = stmt;
	if (!lstmt->lock_CC_for_rb)
	{
		ENTER_CONN_CS(conn);
		lstmt->lock_CC_for_rb = TRUE;
	}
MYLOG(DETAIL_LOG_LEVEL, " %p->accessed=%d opt=%u in_progress=%u prev=%u\n", conn, CC_accessed_db(conn), option, conn->opt_in_progress, conn->opt_previous);
	conn->opt_in_progress &= option;
	switch (stmt->statement_type)
	{
		case STMT_TYPE_SPECIAL:
		case STMT_TYPE_TRANSACTION:
			return ret;
	}
	/* A transaction this statement opens holds only its work. */
	if (!CC_is_in_trans(conn))
		CC_set_stmt_began_trans(conn);
	/*
	 * Every statement that reaches here needs a SAVEPOINT of its own,
	 * including one whose predecessor only read: skipping it on the
	 * grounds that the savepoint set before the read is still good
	 * leaves the rbpoint unmarked as started, and an error then rolls
	 * back the whole transaction. That shortcut holds only where every
	 * write has been recorded as a started rbpoint, which the driver
	 * does not guarantee. The new savepoint sends one more round trip.
	 */
	if (!CC_started_rbpoint(conn))
	{
		BOOL	need_savep = FALSE;

		if (SC_is_rb_stmt(stmt))
		{
			if (CC_is_in_trans(conn)) /* needless to issue SAVEPOINT before the 1st command */
			{
				need_savep = TRUE;
			}
		}
		if (need_savep)
		{
			/*
			 * Establish the internal savepoint with its own round-trip
			 * instead of prepending it to the user's statement.  Bundling
			 * "SAVEPOINT ...; <statement>" into a single simple-query string
			 * means a statement that fails at parse time (e.g. a syntax
			 * error) takes the SAVEPOINT down with it: the SAVEPOINT never
			 * executes, so statement-level rollback has no savepoint to roll
			 * back to and the whole transaction is discarded, silently losing
			 * work done earlier in the transaction (issue #203).  Sending the
			 * SAVEPOINT separately guarantees it is in place before the
			 * statement is parsed, at the cost of one extra round-trip per
			 * rolled-back statement.
			 */
			GenerateSvpCommand(conn, INTERNAL_SAVEPOINT_OPERATION, cmd, sizeof(cmd));
			conn->internal_op = SAVEPOINT_IN_PROGRESS;
			res = CC_send_query(conn, cmd, NULL, 0, NULL);
			conn->internal_op = 0;
			if (QR_command_maybe_successful(res))
				ret = SQL_SUCCESS;
			else
			{
				SC_set_error(stmt, STMT_INTERNAL_ERROR, "internal SAVEPOINT failed", func);
				ret = SQL_ERROR;
			}
			QR_Destructor(res);
		}
	}
	CC_set_accessed_db(conn);
MYLOG(DETAIL_LOG_LEVEL, "leaving %p->accessed=%d\n", conn, CC_accessed_db(conn));
	return ret;
}


/**
 *  @brief Discards the statement savepoint
 *  @param stmt 
 *  @param ret 
 *  @param errorOnly 
 *  @return ret
*/
RETCODE
DiscardStatementSvp(StatementClass *stmt, RETCODE ret, BOOL errorOnly)
{
	CSTR	func = "DiscardStatementSvp";
	ConnectionClass	*conn = SC_get_conn(stmt);
	StatementClass	*estmt;
	BOOL	start_stmt = FALSE;
	BOOL	entered_cs = FALSE;

MYLOG(DETAIL_LOG_LEVEL, "entering %p->accessed=%d is_in=%d is_rb=%d is_tc=%d\n", conn, CC_accessed_db(conn),
CC_is_in_trans(conn), SC_is_rb_stmt(stmt), SC_is_tc_stmt(stmt));
	if (stmt->lock_CC_for_rb)
		MYLOG(0, "in_progress=%u previous=%d\n", conn->opt_in_progress, conn->opt_previous);
	switch (ret)
	{
		case SQL_NEED_DATA:
			/*
			 * The rollback point and the lock of this call end with it,
			 * although the execution goes on when the data arrives. The
			 * rollback state is the connection's, so a statement that
			 * runs on another handle in the meantime would take the
			 * rollback point for its own and, when it fails, roll back
			 * the rows this execution has reported as done. The state
			 * of a call in progress on another thread is left alone.
			 * SQLSetPos and SQLBulkOperations take the lock on their
			 * delegate statement.
			 */
			if (TRY_ENTER_CONN_CS(conn))
			{
				CC_start_stmt(conn);
				LEAVE_CONN_CS(conn);
			}
			for (estmt = stmt; estmt; estmt = estmt->execute_delegate)
			{
				if (estmt->lock_CC_for_rb)
				{
					estmt->lock_CC_for_rb = FALSE;
					LEAVE_CONN_CS(conn);
				}
			}
			break;
		case SQL_ERROR:
			start_stmt = TRUE;
			break;
		default:
			if (!errorOnly)
				start_stmt = TRUE;
			break;
	}
	/*
	 * The rollback state in the connection (rbonerr, internal_svp,
	 * opt_in_progress) belongs to the call that holds the connection lock
	 * for it (lock_CC_for_rb, see SetStatementSvp()). A call that did not
	 * send a query, such as SQLGetData or SQLBindCol, comes here with its
	 * statement's lock only. It tries to take the connection lock. If
	 * another thread holds the connection lock, the rollback state belongs
	 * to that thread. This call must then leave the rollback state as it is
	 * and must not send a ROLLBACK. The ROLLBACK would undo work of the
	 * call on the other thread, and two threads would use the libpq
	 * connection at once. If this call gets the connection lock, it holds
	 * the lock while it reads the rollback state, sends the ROLLBACK and
	 * clears the rollback state.
	 */
	if (!stmt->lock_CC_for_rb)
	{
		if (!TRY_ENTER_CONN_CS(conn))
		{
			if (start_stmt)
			{
				stmt->execinfo = 0;
				stmt->in_rb_call = FALSE;
			}
			return ret;
		}
		entered_cs = TRUE;
	}
	if (!CC_accessed_db(conn) || !CC_is_in_trans(conn))
		goto cleanup;
	if (!SC_is_rb_stmt(stmt) && !SC_is_tc_stmt(stmt))
		goto cleanup;
	if (SQL_ERROR == ret)
	{
		if (CC_started_rbpoint(conn) && conn->internal_svp)
		{
			int	cmd_success = CC_internal_rollback(conn, PER_STATEMENT_ROLLBACK, FALSE);

			if (!cmd_success)
			{
				SC_set_error(stmt, STMT_INTERNAL_ERROR, "internal ROLLBACK failed", func);
				goto cleanup;
			}
		}
		else
		{
			CC_abort(conn);
			goto cleanup;
		}
	}
	else if (errorOnly)
	{
		if (entered_cs)
			LEAVE_CONN_CS(conn);
		return ret;
	}
MYLOG(DETAIL_LOG_LEVEL, "\tret=%d\n", ret);
cleanup:
#ifdef NOT_USED
	if (!SC_is_prepare_statement(stmt) && ONCE_DESCRIBED == stmt->prepared)
		SC_set_prepared(stmt, NOT_YET_PREPARED);
#endif
	if (start_stmt || SQL_ERROR == ret)
	{
		stmt->execinfo = 0;
		stmt->in_rb_call = FALSE;
		if (SQL_ERROR != ret && CC_accessed_db(conn))
		{
			conn->opt_previous = conn->opt_in_progress;
			CC_init_opt_in_progress(conn);
		}
		/*
		 * Clear the rollback state while the connection lock is held. A
		 * statement that waits for the lock must not find the rollback
		 * point of this call marked as started (CC_started_rbpoint()).
		 * SetStatementSvp() does not send a SAVEPOINT for such a statement,
		 * and an error in it rolls back to the savepoint of this call.
		 */
		CC_start_stmt(conn);
		if (stmt->lock_CC_for_rb)
		{
			stmt->lock_CC_for_rb = FALSE;
			LEAVE_CONN_CS(conn);
			MYLOG(DETAIL_LOG_LEVEL, " release conn_lock\n");
		}
	}
	if (entered_cs)
		LEAVE_CONN_CS(conn);
	MYLOG(DETAIL_LOG_LEVEL, "leaving %d\n", ret);
	return ret;
}

/*
 * Given a SQL statement, see if it is an INSERT INTO statement and extract
 * the name of the table (with schema) of the table that was inserted to.
 * (It is needed to resolve any @@identity references in the future.)
 */
void
SC_setInsertedTable(StatementClass *stmt, RETCODE retval)
{
	const char *cmd = stmt->statement;
	ConnectionClass	*conn;
	size_t	len;
	int	entered = 0;

	if (STMT_TYPE_INSERT != stmt->statement_type)
		return;
	if (!SQL_SUCCEEDED(retval))
		return;
	conn = SC_get_conn(stmt);
#ifdef	NOT_USED /* give up the use of lastval() */
	if (PG_VERSION_GE(conn, 8.1)) /* lastval() is available */
		return;
#endif /* NOT_USED */
	/*if (!CC_fake_mss(conn))
		return;*/

	/*
	 * Parse a statement that was just executed. If it looks like an INSERT INTO
	 * statement, try to extract the table name (and schema) of the table that
	 * we inserted into.
	 *
	 * This is by no means fool-proof, we don't implement the whole backend
	 * lexer and grammar here, but should handle most simple INSERT statements.
	 */
	while (isspace((UCHAR) *cmd)) cmd++;
	if (!*cmd)
		return;
	len = 6;
	if (strnicmp(cmd, "insert", len))
		return;
	cmd += len;
	while (isspace((UCHAR) *cmd)) cmd++;
	if (!*cmd)
		return;
	len = 4;
	if (strnicmp(cmd, "into", len))
		return;
	cmd += len;
	while (isspace((UCHAR) *cmd)) cmd++;
	if (!*cmd)
		return;
	/*
	 * conn->schemaIns and conn->tableIns belong to the connection.
	 * Statements on other threads replace them here and read them for
	 * @@identity. The caller's statement lock does not stop those
	 * statements, so hold the connection lock. Without it, one thread can
	 * free a name while another thread reads it.
	 */
	ENTER_INNER_CONN_CS(conn, entered);
	NULL_THE_NAME(conn->schemaIns);
	NULL_THE_NAME(conn->tableIns);

	eatTableIdentifiers((const UCHAR *) cmd, conn, &conn->tableIns, &conn->schemaIns);
	if (!NAME_IS_VALID(conn->tableIns))
		NULL_THE_NAME(conn->schemaIns);
	CLEANUP_FUNC_CONN_CS(entered, conn);
}

/** 
 * @brief Execute a prepared SQL statement 
 * @param hstmt
 * @param flag
 * @return SQL_SUCCESS if successful
 *  
*/
RETCODE		SQL_API
PGAPI_Execute(HSTMT hstmt, UWORD flag)
{
	CSTR func = "PGAPI_Execute";
	StatementClass *stmt = (StatementClass *) hstmt;
	RETCODE		retval = SQL_SUCCESS;
	ConnectionClass	*conn;
	APDFields	*apdopts;
	IPDFields	*ipdopts;
	SQLLEN		i, start_row, end_row;
	BOOL	exec_end = FALSE, recycled = FALSE, recycle = TRUE;
	BOOL	kept_lock = FALSE;
	SQLSMALLINT	num_params;

	MYLOG(0, "entering...%x %p status=%d\n", flag, stmt, stmt->status);

	stmt->has_notice = 0;
	conn = SC_get_conn(stmt);
	apdopts = SC_get_APDF(stmt);

	/*
	 * If the statement was previously described, just recycle the old result
	 * set that contained just the column information.
	 */
	if ((stmt->prepare && stmt->status == STMT_DESCRIBED) ||
	    (stmt->status == STMT_FINISHED && 0 != (flag & PODBC_RECYCLE_STATEMENT)))
	{
		stmt->exec_current_row = -1;
		SC_recycle_statement(stmt);
	}

	MYLOG(0, "clear errors...\n");

	SC_clear_error(stmt);
	if (!stmt->statement)
	{
		SC_set_error(stmt, STMT_NO_STMTSTRING, "This handle does not have a SQL statement stored in it", func);
		MYLOG(0, "problem with handle\n");
		return SQL_ERROR;
	}
	/*
	 * Fetches from the first result of this execution are checked against
	 * the statement's record of the default C types. A record that belongs
	 * to a result after the first (described_later_result) is cleared
	 * here, because the first result can have other columns. See
	 * SC_take_described_ctype().
	 */
	if (stmt->described_later_result)
	{
		SC_clear_described_ctype(stmt);
		stmt->described_later_result = FALSE;
	}

#define	return	DONT_CALL_RETURN_FROM_HERE???

	if (stmt->exec_current_row > 0)
	{
		/*
		 * executing an array of parameters.
		 * Don't recycle the statement.
		 */
		recycle = FALSE;
	}
	else if (PREPARED_PERMANENTLY == stmt->prepared ||
		 PREPARED_TEMPORARILY == stmt->prepared)
	{
		/*
		 * re-executing an prepared statement.
		 * Don't recycle the statement but
		 * discard the old result.
		 */
		recycle = FALSE;
		SC_reset_result_for_rerun(stmt);
	}
	/*
	 * If SQLExecute is being called again, recycle the statement. Note
	 * this should have been done by the application in a call to
	 * SQLFreeStmt(SQL_CLOSE) or SQLCancel.
	 */
	else if (stmt->status == STMT_FINISHED)
	{
		MYLOG(0, "recycling statement (should have been done by app)...\n");
/******** Is this really NEEDED ? ******/
		SC_recycle_statement(stmt);
		recycled = TRUE;
	}
	/* Check if the statement is in the correct state */
	else if ((stmt->prepare && stmt->status != STMT_READY) ||
		(stmt->status != STMT_ALLOCATED && stmt->status != STMT_READY))
	{
		SC_set_error(stmt, STMT_STATUS_ERROR, "The handle does not point to a statement that is ready to be executed", func);
		MYLOG(0, "problem with statement\n");
		retval = SQL_ERROR;
		goto cleanup;
	}

	if (start_row = stmt->exec_start_row, start_row < 0)
		start_row = 0;
	if (end_row = stmt->exec_end_row, end_row < 0)
	{
		end_row = (SQLINTEGER) apdopts->paramset_size - 1;
		if (end_row < 0)
		       end_row = 0;
	}
	if (stmt->exec_current_row < 0)
		stmt->exec_current_row = start_row;
	ipdopts = SC_get_IPDF(stmt);
	num_params = stmt->num_params;
	if (num_params < 0)
		PGAPI_NumParams(stmt, &num_params);
	if (stmt->exec_current_row == start_row)
	{
		/*
		   We sometimes need to know about the PG type of binding
		   parameters even in case of non-prepared statements.
		 */
		int	nCallParse = doNothing;
		BOOL	maybeBatch = FALSE;
		BOOL	loDescribeOnly = FALSE;

		/*
		 * Discard the statements a batch execution left queued when it
		 * was given up in SQLParamData/SQLPutData, by SQLCancel, or by a
		 * parameter conversion that failed on a later row. Only the path
		 * that sends the queue empties it, so without this they would go
		 * to the server ahead of this execution's own rows.
		 */
		if (VALID_EXPBUFFER)
		{
			resetPQExpBuffer(&stmt->stmt_deferred);
			stmt->deferred_fold_pos = -1;
		}
		stmt->count_of_deffered = 0;

		if (end_row > start_row &&
		    SQL_CURSOR_FORWARD_ONLY == stmt->options.cursor_type &&
		    SQL_CONCUR_READ_ONLY == stmt->options.scroll_concurrency &&
		    stmt->batch_size > 1)
			maybeBatch = TRUE;
MYLOG(0, "prepare=%d prepared=%d  batch_size=%d start_row=" FORMAT_LEN "end_row=" FORMAT_LEN " => maybeBatch=%d\n", stmt->prepare, stmt->prepared, stmt->batch_size, start_row, end_row, maybeBatch);
		if (NOT_YET_PREPARED == stmt->prepared)
		{
			if (maybeBatch)
				stmt->use_server_side_prepare = 0;
			switch (nCallParse = HowToPrepareBeforeExec(stmt, TRUE,
							&loDescribeOnly))
			{
				case shouldParse:
					if (retval = prepareParameters(stmt, FALSE), SQL_ERROR == retval)
					{
						/*
						 * The describe of a SQL_BINARY or SQL_VARBINARY
						 * parameter only finds out whether its target is
						 * a large object; without it the parameter is
						 * sent as bytea. When the server rejects the
						 * Parse because it cannot determine a parameter
						 * type (42P18), as for "SELECT ? IS NULL", the
						 * statement must run undescribed. Any other error,
						 * or a describe needed for another parameter,
						 * fails the statement. Inside a transaction the
						 * statement can run only when the statement
						 * savepoint undoes the failed Parse.
						 */
						if (!loDescribeOnly ||
						    NULL == stmt->parsed ||
						    0 != strcmp(stmt->parsed->sqlstate, "42P18"))
							goto cleanup;
						if (CC_is_in_trans(conn) &&
						    !(CC_started_rbpoint(conn) &&
						      conn->internal_svp &&
						      CC_internal_rollback(conn,
							PER_STATEMENT_ROLLBACK, FALSE)))
							goto cleanup;
						MYLOG(0, "running the statement undescribed\n");
						QR_Destructor(stmt->parsed);
						stmt->parsed = NULL;
						SC_free_processed_statements(stmt);
						SC_set_prepared(stmt, NOT_YET_PREPARED);
						SC_clear_error(stmt);
						retval = SQL_SUCCESS;
						nCallParse = doNothing;
					}
					break;
			}
		}
MYLOG(0, "prepareParameters was %s called, prepare state:%d\n", shouldParse == nCallParse ? "" : "not", stmt->prepare);

		if (shouldParse == nCallParse &&
		    PREPARE_BY_THE_DRIVER == stmt->prepare)
		{
			SC_set_Result(stmt, NULL);
		}
		if (0 != (PREPARE_BY_THE_DRIVER & stmt->prepare) &&
		    maybeBatch)
			stmt->exec_type = DEFFERED_EXEC;
		else
			stmt->exec_type = DIRECT_EXEC;

MYLOG(0, "prepare=%d maybeBatch=%d exec_type=%d\n", stmt->prepare, maybeBatch, stmt->exec_type);
		if (ipdopts->param_processed_ptr)
			*ipdopts->param_processed_ptr = 0;
		/*
		 * Initialize param_status_ptr
		 */
		if (ipdopts->param_status_ptr)
		{
			for (i = 0; i <= end_row; i++)
				ipdopts->param_status_ptr[i] = SQL_PARAM_UNUSED;
		}
		if (recycle && !recycled)
		{
			/*
			 * prepareParameters() can have set the rollback point of this
			 * call and taken the connection lock for it (lock_CC_for_rb,
			 * see SetStatementSvp()). SC_recycle_statement() releases the
			 * lock of a statement with lock_CC_for_rb, but the rollback
			 * point stays marked as started. So clear lock_CC_for_rb for
			 * the recycle, and keep the lock until DiscardStatementSvp()
			 * ends the call. Without the lock, a statement of another
			 * thread can run between two rows. It does not set a savepoint,
			 * because the rollback point is marked as started. When it
			 * fails, its rollback undoes the rows sent so far. Ending the
			 * rollback point here is not possible: the large objects that
			 * SQLPutData() writes before the first row are rolled back to
			 * that point when the row fails.
			 */
			kept_lock = stmt->lock_CC_for_rb;
			stmt->lock_CC_for_rb = FALSE;
			SC_recycle_statement(stmt);
			stmt->lock_CC_for_rb = kept_lock;
		}
		if (isSqlServr() &&
		    stmt->external &&
		    0 != stmt->prepare &&
		    PG_VERSION_LT(conn, 8.4) &&
		    SC_can_parse_statement(stmt))
			parse_sqlsvr(stmt);
	}

next_param_row:
	if (stmt->exec_current_row > end_row)
		exec_end = TRUE;
	else if (apdopts->param_operation_ptr)
	{
		while (apdopts->param_operation_ptr[stmt->exec_current_row] == SQL_PARAM_IGNORE)
		{
			if (stmt->exec_current_row >= end_row)
			{
				exec_end = TRUE;
				break;
			}
			++stmt->exec_current_row;
		}
	}
	if (exec_end)
	{
		if (DEFFERED_EXEC == stmt->exec_type )
			retval = Exec_with_parameters_resolved(stmt, LAST_EXEC, &exec_end);
		stmt->exec_current_row = -1;
		goto cleanup;
	}
	/*
	 *	Initialize the current row status
	 */
	if (ipdopts->param_status_ptr)
		ipdopts->param_status_ptr[stmt->exec_current_row] = SQL_PARAM_ERROR;

	/*
	 *	Free any data at exec params before the statement is
	 *	executed again or the next set of parameters is processed.
	 *	If not,	then there will be a memory leak when the next
	 *	SQLParamData/SQLPutData is called.
	 */
	SC_free_params(stmt, STMT_FREE_PARAMS_DATA_AT_EXEC_ONLY);

	/*
	 * Check if statement has any data-at-execute parameters when it is
	 * not in SC_pre_execute.
	 */
	{
		/*
		 * The bound parameters could have possibly changed since the last
		 * execute of this statement?  Therefore check for params and
		 * re-copy.
		 */
		SQLULEN	offset = apdopts->param_offset_ptr ? *apdopts->param_offset_ptr : 0;
		SQLINTEGER	bind_size = apdopts->param_bind_type;
		SQLLEN		current_row = stmt->exec_current_row < 0 ? 0 : stmt->exec_current_row;
		Int4	num_p = num_params < apdopts->allocated ? num_params : apdopts->allocated;

		/*
		 *	Increment the  number of currently processed rows
		 */
		if (ipdopts->param_processed_ptr)
			(*ipdopts->param_processed_ptr)++;
		stmt->data_at_exec = -1;
		for (i = 0; i < num_p; i++)
		{
			SQLLEN	   *pcVal = apdopts->parameters[i].used;

			apdopts->parameters[i].data_at_exec = FALSE;
			/*
			 * The length/indicator of an output-only parameter is set by
			 * the call; before it, it may hold anything.
			 */
			if (i < ipdopts->allocated &&
			    SQL_PARAM_OUTPUT == ipdopts->parameters[i].paramType)
				pcVal = NULL;
			if (pcVal)
			{
				if (bind_size > 0)
					pcVal = LENADDR_SHIFT(pcVal, offset + bind_size * current_row);
				else
					pcVal = LENADDR_SHIFT(pcVal, offset) + current_row;
				if (*pcVal == SQL_DATA_AT_EXEC || *pcVal <= SQL_LEN_DATA_AT_EXEC_OFFSET)
					apdopts->parameters[i].data_at_exec = TRUE;
			}
			/* Check for data at execution parameters */
			if (apdopts->parameters[i].data_at_exec)
			{
				MYLOG(0, "The " FORMAT_LEN "th parameter of " FORMAT_LEN "-row is data at exec(" FORMAT_LEN ")\n", i, current_row, pcVal ? (*pcVal) : -1);
				if (stmt->data_at_exec < 0)
					stmt->data_at_exec = 1;
				else
					stmt->data_at_exec++;
			}
		}

		/*
		 * If there are some data at execution parameters, return need
		 * data
		 */

		/*
		 * SQLParamData and SQLPutData will be used to send params and
		 * execute the statement.
		 */
		if (stmt->data_at_exec > 0)
		{
			/*
			 * Release the connection lock that was kept across
			 * SC_recycle_statement() (kept_lock) before the call returns
			 * SQL_NEED_DATA. SQLParamData and SQLPutData may come from
			 * another thread. They take the connection lock, and would wait
			 * until this thread releases it.
			 */
			if (kept_lock && stmt->lock_CC_for_rb)
			{
				stmt->lock_CC_for_rb = FALSE;
				LEAVE_CONN_CS(conn);
			}
			retval = SQL_NEED_DATA;
			goto cleanup;
		}
	}

	if (0 != (flag & PODBC_WITH_HOLD))
		SC_set_with_hold(stmt);
	retval = Exec_with_parameters_resolved(stmt, stmt->exec_type, &exec_end);
	if (!exec_end)
	{
		goto next_param_row;
	}
cleanup:
MYLOG(0, "leaving %p retval=%d status=%d\n", stmt, retval, stmt->status);
	SC_setInsertedTable(stmt, retval);
#undef	return
	if (SQL_SUCCESS == retval &&
	    STMT_OK > SC_get_errornumber(stmt))
		retval = SQL_SUCCESS_WITH_INFO;
	return retval;
}


RETCODE		SQL_API
PGAPI_Transact(HENV henv,
			   HDBC hdbc,
			   SQLUSMALLINT fType)
{
	CSTR func = "PGAPI_Transact";
	ConnectionClass *conn;
	char		ok;
	int			lf;

	MYLOG(0, "entering hdbc=%p, henv=%p\n", hdbc, henv);

	if (hdbc == SQL_NULL_HDBC && henv == SQL_NULL_HENV)
	{
		CC_log_error(func, "", NULL);
		return SQL_INVALID_HANDLE;
	}

	/*
	 * If hdbc is null and henv is valid, it means transact all
	 * connections on that henv.
	 */
	if (hdbc == SQL_NULL_HDBC && henv != SQL_NULL_HENV)
	{
		/*
		 * A copy of the list: the lock that protects it is not held across
		 * the round trips of the commits.
		 */
		int		conn_count;
		ConnectionClass **conns = EN_get_connections((EnvironmentClass *) henv, &conn_count);
		RETCODE	ret = SQL_SUCCESS;

		if (conn_count < 0)
		{
			EnvironmentClass *env = (EnvironmentClass *) henv;

			env->errornumber = ENV_ALLOC_ERROR;
			env->errormsg = "Couldn't allocate memory for the list of connections.";
			return SQL_ERROR;
		}
		for (lf = 0; lf < conn_count; lf++)
		{
			RETCODE	cret;

			/*
			 * The end of the transaction closes and frees the results
			 * of the connection's statements, which other threads
			 * change under the connection lock (see SC_set_Result()).
			 */
			ENTER_CONN_CS(conns[lf]);
			cret = PGAPI_Transact(henv, (HDBC) conns[lf], fType);
			LEAVE_CONN_CS(conns[lf]);
			if (cret != SQL_SUCCESS)
			{
				ret = SQL_ERROR;
				break;
			}
		}
		free(conns);
		return ret;
	}

	conn = (ConnectionClass *) hdbc;

	if (fType != SQL_COMMIT &&
	    fType != SQL_ROLLBACK)
	{
		CC_set_error(conn, CONN_INVALID_ARGUMENT_NO, "PGAPI_Transact can only be called with SQL_COMMIT or SQL_ROLLBACK as parameter", func);
		return SQL_ERROR;
	}

	/*
	 * When the driver gave the connection up, CC_on_abort(CONN_DEAD) has
	 * already cleared the in-transaction flag, so the test below would take
	 * a discarded transaction for one without work to commit, and report
	 * success for work the server rolled back. A commit on a connection in
	 * this state fails instead. SQL_ROLLBACK is left alone, because the
	 * server has indeed rolled the transaction back.
	 */
	if (SQL_COMMIT == fType && CONN_DOWN == conn->status)
	{
		CC_set_error(conn, CONNECTION_COMMUNICATION_ERROR, "Could not commit, the connection was lost", func);
		CC_log_error(func, "", conn);
		return SQL_ERROR;
	}

	/* If manual commit and in transaction, then proceed. */
	if (CC_loves_visible_trans(conn) && CC_is_in_trans(conn))
	{
		MYLOG(0, "sending on conn %p '%d'\n", conn, fType);

		ok = (SQL_COMMIT == fType) ? CC_commit(conn) : CC_abort(conn);
		if (!ok)
		{
			/* error msg will be in the connection */
			CC_on_abort(conn, NO_TRANS);
			CC_log_error(func, "", conn);
			return SQL_ERROR;
		}
	}
	return SQL_SUCCESS;
}


/*
 *	Give up the large object that PGAPI_PutData() is writing for the
 *	current data-at-execution parameter of estmt. In autocommit mode the
 *	transaction that PGAPI_PutData() began for it must end here, under
 *	the condition PGAPI_ParamData() commits it with. It is committed, not
 *	rolled back, because it may hold the work of other statements, so the
 *	unfinished object is unlinked first. Outside SQLPutData, lobj_fd is
 *	the descriptor of a large object that estmt reads (see convert_lo()),
 *	and must be left alone.
 */
static void
abandon_putdata_lo(StatementClass *estmt)
{
	ConnectionClass *conn = SC_get_conn(estmt);
	PutDataInfo *pdata = SC_get_PDTI(estmt);
	int		param = estmt->current_exec_param;

	if (estmt->lobj_fd < 0 || param < 0 || !estmt->put_data)
		return;
	MYLOG(0, "estmt=%p lobj_fd=%d\n", estmt, estmt->lobj_fd);
	estmt->lobj_fd = -1;
	if (param < pdata->allocated && 0 != pdata->pdata[param].lobj_oid)
	{
		odbc_lo_unlink(conn, pdata->pdata[param].lobj_oid);
		pdata->pdata[param].lobj_oid = 0;
	}

	/* commit transaction if needed */
	if (!CC_cursor_count(conn) && CC_does_autocommit(conn))
		CC_commit(conn);
}


/*
 *	Abandon the data-at-execution operation in progress on stmt.
 *	The callbacks which SQLSetPos/SQLBulkOperations queued on stmt are
 *	run with SQL_ERROR, as PGAPI_ParamData does when the execution fails:
 *	they drop their internal statement and restore the autocommit mode.
 *	Otherwise they would stay queued and be run by the next operation
 *	on stmt, against an internal statement which was never executed.
 */
static void
cancel_data_at_exec(StatementClass *stmt)
{
	StatementClass *estmt = stmt->execute_delegate ? stmt->execute_delegate : stmt;

	/* before the callbacks, which may drop estmt and switch autocommit on */
	abandon_putdata_lo(estmt);
	estmt->data_at_exec = -1;
	estmt->current_exec_param = -1;
	estmt->put_data = FALSE;
	stmt->in_rb_call = FALSE;
	dequeueNeedDataCallback(SQL_ERROR, stmt);
	cancelNeedDataState(stmt);
}


RETCODE		SQL_API
PGAPI_Cancel(HSTMT hstmt)		/* Statement to cancel. */
{
	CSTR func = "PGAPI_Cancel";
	StatementClass *stmt = (StatementClass *) hstmt, *estmt;
	ConnectionClass *conn;
	RETCODE		ret = SQL_SUCCESS;

	MYLOG(0, "entering...\n");

	/* Check if this can handle canceling in the middle of a SQLPutData? */
	if (!stmt)
	{
		SC_log_error(func, "", NULL);
		return SQL_INVALID_HANDLE;
	}
	conn = SC_get_conn(stmt);

	/*
	 * SQLCancel works differently depending on what the statement is
	 * currently doing:
	 *
	 * 1. In the middle of SQLParamData / SQLPutData
	 *    -> cancel the statement
	 *
	 * 2. Running a query asynchronously. (asynchronous mode is not supported
	 *    by psqlODBC)
	 *
	 * 3. Busy running a function in another thread.
	 *    -> Send a query cancel request to the server
	 *
	 * 4. Not doing anything.
	 *    -> in ODBC version 2.0, same as SQLFreeStmt(SQL_CLOSE). In version
	 *       3.5, it has no effect.
	 *
	 * The function running in another thread holds the statement lock, and
	 * it may free execute_delegate, so the delegate is read only under the
	 * lock. If the lock is taken, another thread is in a call on this
	 * statement. Whether that call is an execution shows in the fields
	 * SC_SetExecuting() writes under the common lock: the status of this
	 * statement, and delegate_executing when the executing statement is a
	 * delegate. A call that is not an execution (SQLGetDiagRec() takes the
	 * lock too) must not lead to a cancel request, which the server
	 * applies to whatever query the connection is running, and so could
	 * kill another statement's query.
	 */
	if (!TRY_ENTER_STMT_CS(stmt))
	{
		if (!SC_ExecutionInProgress(stmt))
			return SQL_SUCCESS;
		if (!CC_send_cancel_request(conn))
			return SQL_ERROR;
		return SQL_SUCCESS;
	}
	estmt = stmt->execute_delegate ? stmt->execute_delegate : stmt;
	if (estmt->data_at_exec >= 0)
	{
		/* Waiting for more data from SQLParamData/SQLPutData. Cancel that. */
		/*
		 * Note, any previous data-at-exec buffers will be freed
		 * if they call SQLExecDirect or SQLExecute again.
		 */
		SC_clear_error(stmt);
		cancel_data_at_exec(stmt);
	}
	/*
	 * Otherwise the statement is not executing, and it's not waiting for
	 * params either. Looks like it's not doing anything.
	 */
	LEAVE_STMT_CS(stmt);
	return ret;
}


/*
 *	Returns the SQL string as modified by the driver.
 *	Currently, just copy the input string without modification
 *	observing buffer limits and truncation.
 */
RETCODE		SQL_API
PGAPI_NativeSql(HDBC hdbc,
				const SQLCHAR * szSqlStrIn,
				SQLINTEGER cbSqlStrIn,
				SQLCHAR * szSqlStr,
				SQLINTEGER cbSqlStrMax,
				SQLINTEGER * pcbSqlStr)
{
	CSTR func = "PGAPI_NativeSql";
	size_t		len = 0;
	char	   *ptr;
	ConnectionClass *conn = (ConnectionClass *) hdbc;
	RETCODE		result;

	MYLOG(0, "entering...cbSqlStrIn=" FORMAT_INTEGER "\n", cbSqlStrIn);

	ptr = (cbSqlStrIn == 0) ? "" : make_string(szSqlStrIn, cbSqlStrIn, NULL, 0);
	if (!ptr)
	{
		CC_set_error(conn, CONN_NO_MEMORY_ERROR, "No memory available to store native sql string", func);
		return SQL_ERROR;
	}

	result = SQL_SUCCESS;
	len = strlen(ptr);

	if (szSqlStr)
	{
		strncpy_null((char *) szSqlStr, ptr, cbSqlStrMax);

		if (len >= cbSqlStrMax)
		{
			result = SQL_SUCCESS_WITH_INFO;
			CC_set_error(conn, CONN_TRUNCATED, "The buffer was too small for the NativeSQL.", func);
		}
	}

	if (pcbSqlStr)
		*pcbSqlStr = (SQLINTEGER) len;

	if (cbSqlStrIn)
		free(ptr);

	return result;
}


/*
 *	Supplies parameter data at execution time.
 *	Used in conjunction with SQLPutData.
 */
RETCODE		SQL_API
PGAPI_ParamData(HSTMT hstmt,
				PTR * prgbValue)
{
	CSTR func = "PGAPI_ParamData";
	StatementClass *stmt = (StatementClass *) hstmt, *estmt;
	APDFields	*apdopts;
	IPDFields	*ipdopts;
	RETCODE		retval;
	int		i;
	Int2		num_p;
	ConnectionClass	*conn = NULL;

	MYLOG(0, "entering...\n");

	conn = SC_get_conn(stmt);

	estmt = stmt->execute_delegate ? stmt->execute_delegate : stmt;
	apdopts = SC_get_APDF(estmt);
	MYLOG(0, "\tdata_at_exec=%d, params_alloc=%d\n", estmt->data_at_exec, apdopts->allocated);

	/*
	 * No parameter is pending, so this call has none to abandon: return
	 * without going through cleanup, which would cancel an operation on
	 * stmt.
	 */
	if (estmt->data_at_exec < 0)
	{
		SC_set_error(stmt, STMT_SEQUENCE_ERROR, "No execution-time parameters for this statement", func);
		return SQL_ERROR;
	}

#define	return	DONT_CALL_RETURN_FROM_HERE???
	if (SC_AcceptedCancelRequest(stmt))
	{
		SC_set_error(stmt, STMT_OPERATION_CANCELLED, "Cancel the statement, sorry", func);
		retval = SQL_ERROR;
		goto cleanup;
	}

	if (estmt->data_at_exec > apdopts->allocated)
	{
		SC_set_error(stmt, STMT_SEQUENCE_ERROR, "Too many execution-time parameters were present", func);
		retval = SQL_ERROR;
		goto cleanup;
	}

	/*
	 * The large object is complete. SQLPutData() has closed its descriptor
	 * after each piece, so only the in-line transaction is left to end.
	 */
	if (estmt->lobj_fd >= 0)
	{
		/* commit transaction if needed */
		if (!CC_cursor_count(conn) && CC_does_autocommit(conn))
		{
			if (!CC_commit(conn))
			{
				SC_set_error(stmt, STMT_EXEC_ERROR, "Could not commit (in-line) a transaction", func);
				retval = SQL_ERROR;
				goto cleanup;
			}
		}
		estmt->lobj_fd = -1;
	}

	/* Done, now copy the params and then execute the statement */
	ipdopts = SC_get_IPDF(estmt);
MYLOG(DETAIL_LOG_LEVEL, "ipdopts=%p\n", ipdopts);
	if (estmt->data_at_exec == 0)
	{
		BOOL	exec_end;
		UWORD	flag = SC_is_with_hold(stmt) ? PODBC_WITH_HOLD : 0;

		retval = Exec_with_parameters_resolved(estmt, stmt->exec_type, &exec_end);
		if (exec_end)
		{
			/**SC_reset_delegate(retval, stmt);**/
			retval = dequeueNeedDataCallback(retval, stmt);
			if (SQL_NEED_DATA != retval)
				goto cleanup;
			/*
			 * A callback of SQLSetPos or SQLBulkOperations has started
			 * the next row on a new delegate statement, and that row has
			 * data-at-execution columns too. Its parameters, not those of
			 * the dropped estmt, give the token below.
			 */
			estmt = stmt->execute_delegate ? stmt->execute_delegate : stmt;
			apdopts = SC_get_APDF(estmt);
			ipdopts = SC_get_IPDF(estmt);
		}
		else if (retval = PGAPI_Execute(estmt, flag), SQL_NEED_DATA != retval)
		{
			goto cleanup;
		}
	}

	/*
	 * Set beginning param;  if first time SQLParamData is called , start
	 * at 0. Otherwise, start at the last parameter + 1.
	 */
	i = estmt->current_exec_param >= 0 ? estmt->current_exec_param + 1 : 0;

	num_p = estmt->num_params;
	if (num_p < 0)
		PGAPI_NumParams(estmt, &num_p);
MYLOG(DETAIL_LOG_LEVEL, "i=%d allocated=%d num_p=%d\n", i, apdopts->allocated, num_p);
	if (num_p > apdopts->allocated)
		num_p = apdopts->allocated;
	/* At least 1 data at execution parameter, so Fill in the token value */
	for (; i < num_p; i++)
	{
MYLOG(DETAIL_LOG_LEVEL, "i=%d", i);
		if (apdopts->parameters[i].data_at_exec)
		{
MYPRINTF(DETAIL_LOG_LEVEL, " at exec buffer=%p", apdopts->parameters[i].buffer);
			estmt->data_at_exec--;
			estmt->current_exec_param = i;
			estmt->put_data = FALSE;
			if (prgbValue)
			{
				/* returns token here */
				if (stmt->execute_delegate)
				{
					SQLULEN	offset = apdopts->param_offset_ptr ? *apdopts->param_offset_ptr : 0;
					SQLLEN	perrow = apdopts->param_bind_type;

					if (perrow <= 0)
					{
						/*
						 * column-wise binding: the rows of a fixed-length
						 * C type are sizeof(type) apart, BufferLength
						 * only counts for character and binary data.
						 */
						Int2	ctype = apdopts->parameters[i].CType;

						if (SQL_C_DEFAULT == ctype && i < ipdopts->allocated)
							ctype = sqltype_to_default_ctype(conn, ipdopts->parameters[i].SQLType);
						if (perrow = ctype_length(ctype), perrow <= 0)
							perrow = apdopts->parameters[i].buflen;
					}

MYPRINTF(DETAIL_LOG_LEVEL, " offset=" FORMAT_LEN " perrow=" FORMAT_LEN, offset, perrow);
					*prgbValue = apdopts->parameters[i].buffer + offset + estmt->exec_current_row * perrow;
				}
				else
					*prgbValue = apdopts->parameters[i].buffer;
			}
			break;
		}
MYPRINTF(DETAIL_LOG_LEVEL, "\n");
	}

	retval = SQL_NEED_DATA;
MYLOG(DETAIL_LOG_LEVEL, "return SQL_NEED_DATA\n");
cleanup:
#undef	return
	/*
	 * SQLParamData failed: the driver manager leaves the need-data state,
	 * so the operation can't be continued. Finish it as failed instead of
	 * leaving its callbacks queued with autocommit off. When the final
	 * execution failed, the callbacks have run already and this only
	 * resets the data-at-execution state.
	 */
	if (SQL_ERROR == retval)
		cancel_data_at_exec(stmt);
	SC_setInsertedTable(stmt, retval);
	MYLOG(0, "leaving %d\n", retval);
	return retval;
}


/*
 *	Supplies parameter data at execution time.
 *	Used in conjunction with SQLParamData.
 */
RETCODE		SQL_API
PGAPI_PutData(HSTMT hstmt,
			  PTR rgbValue,
			  SQLLEN cbValue)
{
	CSTR func = "PGAPI_PutData";
	StatementClass *stmt = (StatementClass *) hstmt, *estmt;
	ConnectionClass *conn;
	RETCODE		retval = SQL_SUCCESS;
	APDFields	*apdopts;
	IPDFields	*ipdopts;
	PutDataInfo	*pdata;
	SQLLEN		old_pos;
	ParameterInfoClass *current_param;
	ParameterImplClass *current_iparam;
	PutDataClass	*current_pdata;
	char	   *putbuf, *allocbuf = NULL;
	Int2		ctype;
	OID			pgtype;
	SQLLEN		putlen;
	BOOL		lenset = FALSE, handling_lo = FALSE;
	int		fd;
	Int4		written;
	int		func_cs_count = 0;
	BOOL		lo_failed = FALSE;

	MYLOG(0, "entering...\n");

	estmt = stmt->execute_delegate ? stmt->execute_delegate : stmt;
	if (estmt->current_exec_param < 0)
	{
		SC_set_error(stmt, STMT_SEQUENCE_ERROR, "Previous call was not SQLPutData or SQLParamData", func);
		return SQL_ERROR;
	}

	/* The cleanup code reads conn, so every goto cleanup must follow this. */
	conn = SC_get_conn(estmt);
#define	return	DONT_CALL_RETURN_FROM_HERE???
	if (SC_AcceptedCancelRequest(stmt))
	{
		SC_set_error(stmt, STMT_OPERATION_CANCELLED, "Cancel the statement, sorry.", func);
		retval = SQL_ERROR;
		goto cleanup;
	}

	apdopts = SC_get_APDF(estmt);
	/*
	 * PGAPI_ParamData() chooses current_exec_param within the APD.
	 * SQLBindParameter makes room for a parameter in the APD, the IPD and
	 * the put-data array together, but setting descriptor fields makes
	 * room in that one descriptor only. So the IPD and the put-data array
	 * must be brought up to the APD's size here, and the parameter must
	 * be inside all three before any of them is indexed. An array that
	 * could not be allocated has a size of 0.
	 */
	ipdopts = SC_get_IPDF(estmt);
	pdata = SC_get_PDTI(estmt);
	if (estmt->current_exec_param >= apdopts->allocated)
	{
		SC_set_error(stmt, STMT_SEQUENCE_ERROR, "The parameter SQLParamData asked for is not in the APD any more", func);
		retval = SQL_ERROR;
		goto cleanup;
	}
	extend_iparameter_bindings(ipdopts, apdopts->allocated);
	extend_putdata_info(pdata, apdopts->allocated, FALSE);
	if (estmt->current_exec_param >= ipdopts->allocated ||
	    estmt->current_exec_param >= pdata->allocated)
	{
		SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "Out of memory in PGAPI_PutData (0)", func);
		retval = SQL_ERROR;
		goto cleanup;
	}
	current_param = &(apdopts->parameters[estmt->current_exec_param]);
	current_iparam = &(ipdopts->parameters[estmt->current_exec_param]);
	current_pdata = &(pdata->pdata[estmt->current_exec_param]);
	ctype = current_param->CType;

	if (ctype == SQL_C_DEFAULT)
	{
		ctype = sqltype_to_default_ctype(conn, current_iparam->SQLType);
#ifdef	UNICODE_SUPPORT
		if (SQL_C_WCHAR == ctype &&
		    CC_default_is_c(conn))
			ctype = SQL_C_CHAR;
#endif
	}
	if (SQL_NTS == cbValue)
	{
#ifdef	UNICODE_SUPPORT
		if (SQL_C_WCHAR == ctype)
		{
			putlen = WCLEN * ucs2strlen((SQLWCHAR *) rgbValue);
			lenset = TRUE;
		}
		else
#endif /* UNICODE_SUPPORT */
		if (SQL_C_CHAR == ctype)
		{
			putlen = strlen(rgbValue);
			lenset = TRUE;
		}
	}
	if (!lenset)
	{
		if (cbValue == SQL_NULL_DATA || cbValue == SQL_DEFAULT_PARAM)
			putlen = cbValue;
		else if (cbValue < 0)
		{
			SC_set_error(stmt, STMT_INVALID_ARGUMENT_NO, "Invalid string or buffer length", func);
			retval = SQL_ERROR;
			goto cleanup;
		}
		else
#ifdef	UNICODE_SUPPORT
		if (ctype == SQL_C_CHAR || ctype == SQL_C_BINARY || ctype == SQL_C_WCHAR)
#else
		if (ctype == SQL_C_CHAR || ctype == SQL_C_BINARY)
#endif /* UNICODE_SUPPORT */
			putlen = cbValue;
		else
			putlen = ctype_length(ctype);
	}
	putbuf = rgbValue;
	pgtype = PIC_dsp_pgtype(conn, *current_iparam);
	/*
	 * When lo is a domain, ResolveOneParam() sends a binary value for an
	 * oid target as the oid of a new large object. It creates the large
	 * object for a bound buffer. For data at execution this function must
	 * create it. Otherwise ResolveOneParam() sends lobj_oid 0.
	 */
	handling_lo = (pgtype == conn->lobj_type ||
				   (PG_TYPE_OID == pgtype && conn->lo_is_domain &&
					(SQL_BINARY == current_iparam->SQLType ||
					 SQL_VARBINARY == current_iparam->SQLType ||
					 SQL_LONGVARBINARY == current_iparam->SQLType)));
	/* A null or default indicator is not a length of text to decode. */
	if (handling_lo && SQL_C_CHAR == ctype && putlen >= 0)
	{
		allocbuf = malloc(putlen / 2 + 1);
		if (allocbuf)
		{
			putlen = pg_hex2bin(rgbValue, allocbuf, putlen);
			putbuf = allocbuf;
		}
	}

	if (!estmt->put_data)
	{							/* first call */
		MYLOG(0, "(1) cbValue = " FORMAT_LEN "\n", cbValue);

		estmt->put_data = TRUE;

		current_pdata->EXEC_used = (SQLLEN *) malloc(sizeof(SQLLEN));
		if (!current_pdata->EXEC_used)
		{
			SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "Out of memory in PGAPI_PutData (1)", func);
			retval = SQL_ERROR;
			goto cleanup;
		}

		*current_pdata->EXEC_used = putlen;

		if (cbValue == SQL_NULL_DATA || cbValue == SQL_DEFAULT_PARAM)
		{
			retval = SQL_SUCCESS;
			goto cleanup;
		}

		/* Handle Long Var Binary with Large Objects */
		/* if (current_iparam->SQLType == SQL_LONGVARBINARY) */
		if (handling_lo)
		{
			/*
			 * The call that returned SQL_NEED_DATA has ended its rollback
			 * point. The large object functions below need one of this
			 * call, or an error in them aborts the whole transaction.
			 */
			if (CC_is_in_trans(conn) &&
				SQL_ERROR == SetStatementSvp(stmt, 0))
			{
				retval = SQL_ERROR;
				goto cleanup;
			}
			/*
			 * Hold the connection lock from the BEGIN until
			 * odbc_lo_close(). Without it, a statement on another thread
			 * can end the transaction while the descriptor is open, and the
			 * data would be written into another large object, see
			 * convert_lo().
			 */
			ENTER_INNER_CONN_CS(conn, func_cs_count);
			/* begin transaction if needed */
			if (!CC_is_in_trans(conn))
			{
				if (!CC_begin(conn))
				{
					SC_set_error(stmt, STMT_EXEC_ERROR, "Could not begin (in-line) a transaction", func);
					retval = SQL_ERROR;
					goto cleanup;
				}
			}

			/* store the oid */
			current_pdata->lobj_oid = odbc_lo_creat(conn, INV_READ | INV_WRITE);
			if (current_pdata->lobj_oid == 0)
			{
				SC_set_error(stmt, STMT_EXEC_ERROR, "Couldnt create large object.", func);
				lo_failed = TRUE;
				retval = SQL_ERROR;
				goto cleanup;
			}

			/*
			 * major hack -- to allow convert to see somethings there have
			 * to modify convert to handle this better
			 */
			/***current_param->EXEC_buffer = (char *) &current_param->lobj_oid;***/

			fd = odbc_lo_open(conn, current_pdata->lobj_oid, INV_WRITE);
			if (fd < 0)
			{
				SC_set_error(stmt, STMT_EXEC_ERROR, "Couldnt open large object for writing.", func);
				lo_failed = TRUE;
				retval = SQL_ERROR;
				goto cleanup;
			}
			/*
			 * lobj_fd >= 0 tells PGAPI_ParamData() to end the in-line
			 * transaction. The descriptor is closed after this piece. The
			 * next piece opens the large object again by its oid.
			 */
			estmt->lobj_fd = fd;

			written = odbc_lo_write(conn, fd, putbuf, (Int4) putlen);
			MYLOG(0, "lo_write: cbValue=" FORMAT_LEN ", wrote %d bytes\n",
				  putlen, written);
			odbc_lo_close(conn, fd);
			if (written < 0)
			{
				SC_set_error(stmt, STMT_EXEC_ERROR,
							 "Couldnt write to large object.", func);
				lo_failed = TRUE;
				retval = SQL_ERROR;
				goto cleanup;
			}
			LEAVE_INNER_CONN_CS(func_cs_count, conn);
		}
		else
		{
			current_pdata->EXEC_buffer = malloc(putlen + 1);
			if (!current_pdata->EXEC_buffer)
			{
				SC_set_error(stmt, STMT_NO_MEMORY_ERROR, "Out of memory in PGAPI_PutData (2)", func);
				retval = SQL_ERROR;
				goto cleanup;
			}
			memcpy(current_pdata->EXEC_buffer, putbuf, putlen);
			current_pdata->EXEC_buffer[putlen] = '\0';
		}
	}
	else
	{
		/* calling SQLPutData more than once */
		MYLOG(0, "(>1) cbValue = " FORMAT_LEN "\n", cbValue);

		/* SQLBindParameter on this parameter frees what was put so far */
		if (!current_pdata->EXEC_used)
		{
			SC_set_error(stmt, STMT_SEQUENCE_ERROR, "The parameter was bound again after SQLPutData had data for it", func);
			retval = SQL_ERROR;
			goto cleanup;
		}
		if (*current_pdata->EXEC_used < 0)
		{
			SC_set_error(stmt, STMT_SEQUENCE_ERROR, "Cannot append data after a null or default parameter indicator", func);
			retval = SQL_ERROR;
			goto cleanup;
		}
		/* A null or default indicator after data is not a length. */
		if (putlen < 0)
		{
			SC_set_error(stmt, STMT_INTERNAL_ERROR, "bad cbValue", func);
			retval = SQL_ERROR;
			goto cleanup;
		}

		/* if (current_iparam->SQLType == SQL_LONGVARBINARY) */
		if (handling_lo)
		{
			/*
			 * A descriptor is not kept between calls, see convert_lo():
			 * another statement may have ended the transaction it was
			 * opened in since the previous piece. Reopen the large object
			 * that the first piece created, by its oid (lobj_oid), and
			 * append to it.
			 */
			if (estmt->lobj_fd < 0)
			{
				SC_set_error(stmt, STMT_SEQUENCE_ERROR,
							 "No large object is being written for this "
							 "parameter", func);
				retval = SQL_ERROR;
				goto cleanup;
			}

			/*
			 * Hold the connection lock until odbc_lo_close(): another
			 * statement must not end the transaction while the descriptor
			 * is open.
			 */
			ENTER_INNER_CONN_CS(conn, func_cs_count);
			/* begin transaction if needed */
			if (!CC_is_in_trans(conn))
			{
				if (!CC_begin(conn))
				{
					SC_set_error(stmt, STMT_EXEC_ERROR,
								 "Could not begin (in-line) a transaction",
								 func);
					retval = SQL_ERROR;
					goto cleanup;
				}
			}

			fd = odbc_lo_open(conn, current_pdata->lobj_oid, INV_WRITE);
			if (fd < 0)
			{
				SC_set_error(stmt, STMT_EXEC_ERROR,
							 "Couldnt open large object for writing.", func);
				lo_failed = TRUE;
				retval = SQL_ERROR;
				goto cleanup;
			}

			if (odbc_lo_lseek64(conn, fd, 0L, SEEK_END) < 0)
				written = -1;
			else
				written = odbc_lo_write(conn, fd, putbuf, (Int4) putlen);
			MYLOG(0, "lo_write(2): cbValue = " FORMAT_LEN
				  ", wrote %d bytes\n", putlen, written);
			odbc_lo_close(conn, fd);
			if (written < 0)
			{
				SC_set_error(stmt, STMT_EXEC_ERROR,
							 "Couldnt write to large object.", func);
				lo_failed = TRUE;
				retval = SQL_ERROR;
				goto cleanup;
			}
			LEAVE_INNER_CONN_CS(func_cs_count, conn);

			*current_pdata->EXEC_used += putlen;
		}
		else
		{
			old_pos = *current_pdata->EXEC_used;
			if (putlen > 0)
			{
				SQLLEN	used = *current_pdata->EXEC_used + putlen;
				SQLLEN allocsize;
				char *buffer;

				for (allocsize = (1 << 4); allocsize <= used; allocsize <<= 1) ;
				MYLOG(0, "        cbValue = " FORMAT_LEN ", old_pos = " FORMAT_LEN ", *used = " FORMAT_LEN "\n", putlen, old_pos, used);

				/* dont lose the old pointer in case out of memory */
				buffer = realloc(current_pdata->EXEC_buffer, allocsize);
				if (!buffer)
				{
					SC_set_error(stmt, STMT_NO_MEMORY_ERROR,"Out of memory in PGAPI_PutData (3)", func);
					retval = SQL_ERROR;
					goto cleanup;
				}

				memcpy(&buffer[old_pos], putbuf, putlen);
				buffer[used] = '\0';

				/* reassign buffer incase realloc moved it */
				*current_pdata->EXEC_used = used;
				current_pdata->EXEC_buffer = buffer;
			}
			/* a piece of length 0 is valid and appends no byte */
		}
	}

	retval = SQL_SUCCESS;
cleanup:
#undef	return
	/*
	 * A large-object call that failed after the BEGIN has aborted the
	 * transaction. In autocommit mode that is the driver's in-line
	 * transaction, so end it here, while the connection is locked.
	 * Otherwise every later statement on the connection fails with 25P02,
	 * and SQLEndTran cannot end the transaction. The ROLLBACK ends the
	 * in-line transaction, so lobj_fd is reset. With lobj_fd >= 0,
	 * SC_abandon_lo() would commit the transaction that is open when the
	 * statement is closed, which is another transaction.
	 */
	if (lo_failed && CC_does_autocommit(conn))
	{
		CC_abort(conn);
		estmt->lobj_fd = -1;
	}
	CLEANUP_FUNC_CONN_CS(func_cs_count, SC_get_conn(estmt));
	if (allocbuf)
		free(allocbuf);
	/*
	 * SQLPutData failed: the driver manager leaves the need-data state,
	 * so the application can't go on with SQLParamData. Finish the
	 * operation as failed instead of leaving it behind.
	 */
	if (SQL_ERROR == retval)
		cancel_data_at_exec(stmt);

	return retval;
}
