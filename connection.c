/*------
 * Module:			connection.c
 *
 * Description:		This module contains routines related to
 *					connecting to and disconnecting from the Postgres DBMS.
 *
 * Classes:			ConnectionClass (Functions prefix: "CC_")
 *
 * API functions:	SQLAllocConnect, SQLConnect, SQLDisconnect, SQLFreeConnect,
 *					SQLBrowseConnect(NI)
 *
 * Comments:		See "readme.txt" for copyright and license information.
 *-------
 */
/* Multibyte support	Eiji Tokuya 2001-03-15 */

/*	TryEnterCritiaclSection needs the following #define */
#ifndef	_WIN32_WINNT
#define	_WIN32_WINNT	0x0400
#endif /* _WIN32_WINNT */

#include "connection.h"

#include "misc.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* for htonl */
#ifdef WIN32
#include <Winsock2.h>
#else
#include <arpa/inet.h>
#endif

#include "environ.h"
#include "statement.h"
#include "qresult.h"
#include "lobj.h"
#include "dlg_specific.h"
#include "loadlib.h"

#include "multibyte.h"

#include "pgapifunc.h"

#define	SAFE_STR(s)	(NULL != (s) ? (s) : "(null)")

#define STMT_INCREMENT 16		/* how many statement holders to allocate
								 * at a time */

static SQLRETURN CC_lookup_lo(ConnectionClass *self);
static BOOL CC_close_eof_cursors(ConnectionClass *self);

static void LIBPQ_update_transaction_status(ConnectionClass *self);


static void CC_set_error_if_not_set(ConnectionClass *self, int errornumber, const char *errormsg, const char *func)
{
	int	errornum = CC_get_errornumber(self);
	const char *errmsg = CC_get_errormsg(self);

	if (errornumber == 0)
		return;
	if (errornumber > 0)
	{
		if (errornum <= 0)
			CC_set_error(self, errornumber, errormsg, func);
		else if (!errmsg)
			CC_set_errormsg(self, errormsg);
	}
	else if (errornum == 0)
		CC_set_error(self, errornumber, errormsg, func);
	else if (errornum < 0 && !errmsg)
		CC_set_errormsg(self, errormsg);
}

RETCODE		SQL_API
PGAPI_AllocConnect(HENV henv,
				   HDBC * phdbc)
{
	EnvironmentClass *env = (EnvironmentClass *) henv;
	ConnectionClass *conn;
	CSTR func = "PGAPI_AllocConnect";

	MYLOG(0, "entering...\n");

	conn = CC_Constructor();
	MYLOG(0, "**** henv = %p, conn = %p\n", henv, conn);

	if (!conn)
	{
		env->errormsg = "Couldn't allocate memory for Connection object.";
		env->errornumber = ENV_ALLOC_ERROR;
		*phdbc = SQL_NULL_HDBC;
		EN_log_error(func, "", env);
		return SQL_ERROR;
	}

	if (!EN_add_connection(env, conn))
	{
		env->errormsg = "Maximum number of connections exceeded.";
		env->errornumber = ENV_ALLOC_ERROR;
		CC_Destructor(conn);
		*phdbc = SQL_NULL_HDBC;
		EN_log_error(func, "", env);
		return SQL_ERROR;
	}

	if (phdbc)
		*phdbc = (HDBC) conn;

	return SQL_SUCCESS;
}


RETCODE		SQL_API
PGAPI_Connect(HDBC hdbc,
			  const SQLCHAR * szDSN,
			  SQLSMALLINT cbDSN,
			  const SQLCHAR * szUID,
			  SQLSMALLINT cbUID,
			  const SQLCHAR * szAuthStr,
			  SQLSMALLINT cbAuthStr)
{
	ConnectionClass *conn = (ConnectionClass *) hdbc;
	ConnInfo   *ci;
	CSTR func = "PGAPI_Connect";
	RETCODE	ret = SQL_SUCCESS;
	char	fchar, *tmpstr;

	MYLOG(0, "entering..cbDSN=%hi.\n", cbDSN);

	if (!conn)
	{
		CC_log_error(func, "", NULL);
		return SQL_INVALID_HANDLE;
	}

	ci = &conn->connInfo;
	CC_conninfo_init(ci, INIT_GLOBALS);

	tmpstr = make_string(szDSN, cbDSN, NULL, 0);
	if (tmpstr)
	{
		COPY_SETTING(ci, dsn, tmpstr, CI_TOO_LONG_DSN);
		free(tmpstr);
	}

	/* get the values for the DSN from the registry */
	getDSNinfo(ci, NULL);

	logs_on_off(1, ci->drivers.debug, ci->drivers.commlog);
	/* initialize pg_version from connInfo.protocol    */
	CC_initialize_pg_version(conn);

	/*
	 * override values from DSN info with UID and authStr(pwd) This only
	 * occurs if the values are actually there.
	 */
	tmpstr = make_string(szUID, cbUID, NULL, 0);
	if (tmpstr)
	{
		/* an empty string keeps the user name of the DSN */
		if (tmpstr[0])
			COPY_SETTING(ci, username, tmpstr, CI_TOO_LONG_USERNAME);
		free(tmpstr);
	}
	tmpstr = make_string(szAuthStr, cbAuthStr, NULL, 0);
	if (tmpstr)
	{
		if (tmpstr[0]) /* non-empty string is specified */
			STR_TO_NAME(ci->password, tmpstr);
		free(tmpstr);
	}

	MYLOG(0, "conn = %p (DSN='%s', UID='%s', PWD='%s')\n", conn, ci->dsn, ci->username, NAME_IS_VALID(ci->password) ? REDACTED_CONNINFO_VALUE : "");

	if ((fchar = CC_connect(conn, NULL)) <= 0)
	{
		/* Error messages are filled in */
		CC_log_error(func, "Error on CC_connect", conn);
		ret = SQL_ERROR;
	}
	if (SQL_SUCCESS == ret && 2 == fchar)
		ret = SQL_SUCCESS_WITH_INFO;

	MYLOG(0, "leaving..%d.\n", ret);

	return ret;
}


RETCODE		SQL_API
PGAPI_BrowseConnect(HDBC hdbc,
					const SQLCHAR * szConnStrIn,
					SQLSMALLINT cbConnStrIn,
					SQLCHAR * szConnStrOut,
					SQLSMALLINT cbConnStrOutMax,
					SQLSMALLINT * pcbConnStrOut)
{
	CSTR func = "PGAPI_BrowseConnect";
	ConnectionClass *conn = (ConnectionClass *) hdbc;

	MYLOG(0, "entering...\n");

	CC_set_error(conn, CONN_NOT_IMPLEMENTED_ERROR, "Function not implemented", func);
	return SQL_ERROR;
}


/* Drop any hstmts open on hdbc and disconnect from database */
RETCODE		SQL_API
PGAPI_Disconnect(HDBC hdbc)
{
	ConnectionClass *conn = (ConnectionClass *) hdbc;
	CSTR func = "PGAPI_Disconnect";


	MYLOG(0, "entering...\n");

	if (!conn)
	{
		CC_log_error(func, "", NULL);
		return SQL_INVALID_HANDLE;
	}

	if (conn->status == CONN_EXECUTING)
	{
		CC_set_error(conn, CONN_IN_USE, "A transaction is currently being executed", func);
		return SQL_ERROR;
	}

	logs_on_off(-1, conn->connInfo.drivers.debug, conn->connInfo.drivers.commlog);
	MYLOG(0, "about to CC_cleanup\n");

	/* Close the connection and free statements */
	CC_cleanup(conn, FALSE);

	MYLOG(0, "done CC_cleanup\n");
	MYLOG(0, "leaving...\n");

	return SQL_SUCCESS;
}


RETCODE		SQL_API
PGAPI_FreeConnect(HDBC hdbc)
{
	ConnectionClass *conn = (ConnectionClass *) hdbc;
	CSTR func = "PGAPI_FreeConnect";
	EnvironmentClass *env;

	MYLOG(0, "entering...hdbc=%p\n", hdbc);

	if (!conn)
	{
		CC_log_error(func, "", NULL);
		return SQL_INVALID_HANDLE;
	}

	/* Remove the connection from the environment */
	if (NULL != (env = CC_get_env(conn)) &&
	    !EN_remove_connection(env, conn))
	{
		CC_set_error(conn, CONN_IN_USE, "A transaction is currently being executed", func);
		return SQL_ERROR;
	}

	CC_Destructor(conn);

	MYLOG(0, "leaving...\n");

	return SQL_SUCCESS;
}

/*
 *		IMPLEMENTATION CONNECTION CLASS
 */

static ConnectionClass *
CC_alloc(void)
{
	return (ConnectionClass *) calloc(sizeof(ConnectionClass), 1);
}

static void
CC_lockinit(ConnectionClass *self)
{
	INIT_CONNLOCK(self);
	INIT_CONN_CS(self);
}

static ConnectionClass *
CC_initialize(ConnectionClass *rv, BOOL lockinit)
{
	size_t		clear_size;

#if defined(WIN_MULTITHREAD_SUPPORT) || defined(POSIX_THREADMUTEX_SUPPORT)
	clear_size = (char *)&(rv->cs) - (char *)rv;
#else
	clear_size = sizeof(ConnectionClass);
#endif /* WIN_MULTITHREAD_SUPPORT */

	pg_memset(rv, 0, clear_size);
	rv->status = CONN_NOT_CONNECTED;
	rv->transact_status = CONN_IN_AUTOCOMMIT;		/* autocommit by default */
	rv->unnamed_prepared_stmt = NULL;

	rv->stmts = (StatementClass **) malloc(sizeof(StatementClass *) * STMT_INCREMENT);
	if (!rv->stmts)
		goto cleanup;
	pg_memset(rv->stmts, 0, sizeof(StatementClass *) * STMT_INCREMENT);

	rv->num_stmts = STMT_INCREMENT;
	rv->descs = (DescriptorClass **) malloc(sizeof(DescriptorClass *) * STMT_INCREMENT);
	if (!rv->descs)
		goto cleanup;
	pg_memset(rv->descs, 0, sizeof(DescriptorClass *) * STMT_INCREMENT);

	rv->num_descs = STMT_INCREMENT;

	rv->lobj_type = PG_TYPE_LO_UNDEFINED;
	if (isMsAccess())
		rv->ms_jet = 1;
	rv->isolation = 0; // means initially unknown server's default isolation
	rv->mb_maxbyte_per_char = 1;
	rv->max_identifier_length = -1;
	rv->autocommit_public = SQL_AUTOCOMMIT_ON;

	/* Initialize statement options to defaults */
	/* Statements under this conn will inherit these options */

	InitializeStatementOptions(&rv->stmtOptions);
	InitializeARDFields(&rv->ardOptions);
	InitializeAPDFields(&rv->apdOptions);
#ifdef	_HANDLE_ENLIST_IN_DTC_
	rv->asdum = NULL;
	rv->gTranInfo = 0;
#endif /* _HANDLE_ENLIST_IN_DTC_ */
	if (lockinit)
		CC_lockinit(rv);

	return rv;

cleanup:
	CC_Destructor(rv);
	return NULL;
}

ConnectionClass *
CC_Constructor()
{
	ConnectionClass *rv, *retrv = NULL;

	if (rv = CC_alloc(), NULL != rv)
		retrv = CC_initialize(rv, TRUE);
	return retrv;
}

char
CC_Destructor(ConnectionClass *self)
{
	MYLOG(0, "entering self=%p\n", self);

	if (self->status == CONN_EXECUTING)
		return 0;

#ifdef	_HANDLE_ENLIST_IN_DTC_
	/*
	 * SQLDisconnect detaches the connection from its MSDTC enlistment.  Make
	 * sure that no enlistment keeps a pointer to the connection freed below.
	 */
	if (NULL != self->asdum)
		CALL_DtcOnDisconnect(self);
#endif /* _HANDLE_ENLIST_IN_DTC_ */

	CC_cleanup(self, FALSE);			/* cleanup socket and statements */

	MYLOG(0, "after CC_Cleanup\n");

	/* Free up statement holders */
	if (self->stmts)
	{
		free(self->stmts);
		self->stmts = NULL;
	}
	if (self->descs)
	{
		free(self->descs);
		self->descs = NULL;
	}
	MYLOG(0, "after free statement holders\n");

	NULL_THE_NAME(self->schemaIns);
	NULL_THE_NAME(self->tableIns);
	CC_conninfo_release(&self->connInfo);
	if (self->__error_message)
		free(self->__error_message);
	DELETE_CONN_CS(self);
	DELETE_CONNLOCK(self);
	free(self);

	MYLOG(0, "leaving\n");

	return 1;
}


/*	Return how many cursors are opened on this connection */
int
CC_cursor_count(ConnectionClass *self)
{
	StatementClass *stmt;
	int			i,
				count = 0;
	int			func_cs_count = 0;
	QResultClass		*res;

	MYLOG(0, "self=%p, num_stmts=%d\n", self, self->num_stmts);

	/* see CC_close_eof_cursors() about the locks */
	ENTER_INNER_CONN_CS(self, func_cs_count);
	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (stmt = self->stmts[i], NULL == stmt)
			continue;
		for (res = SC_get_Result(stmt); res; res = QR_nextr(res))
		{
			if (QR_get_cursor(res))
				count++;
		}
	}
	CONNLOCK_RELEASE(self);
	CLEANUP_FUNC_CONN_CS(func_cs_count, self);

	MYLOG(0, "leaving %d\n", count);

	return count;
}


void
CC_clear_error(ConnectionClass *self)
{
	if (!self)	return;
	CONNLOCK_ACQUIRE(self);
	self->__error_number = 0;
	if (self->__error_message)
	{
		free(self->__error_message);
		self->__error_message = NULL;
	}
	self->sqlstate[0] = '\0';
	CONNLOCK_RELEASE(self);
}

void
CC_examine_global_transaction(ConnectionClass *self)
{
	if (!self)	return;
#ifdef	_HANDLE_ENLIST_IN_DTC_
	if (CC_is_in_global_trans(self))
		CALL_IsolateDtcConn(self, TRUE);
#endif /* _HANDLE_ENLIST_IN_DTC_ */
}


CSTR	bgncmd = "BEGIN";
CSTR	cmtcmd = "COMMIT";
CSTR	rbkcmd = "ROLLBACK";
CSTR	svpcmd = "SAVEPOINT";
CSTR	per_query_svp = "_per_query_svp_";
CSTR	rlscmd = "RELEASE";

/*
 *	Used to begin a transaction.
 */
char
CC_begin(ConnectionClass *self)
{
	char	ret = TRUE;
	int		func_cs_count = 0;

	/*
	 * An MSDTC abort runs on another thread. Under the connection lock it
	 * marks the connection as aborted and rolls the transaction back.
	 * This function tests that mark and then sends BEGIN, so it holds the
	 * lock for both. Without the lock, the abort can run between the test
	 * and the BEGIN. The BEGIN then starts a new transaction. The
	 * application expects its next statements to be part of the
	 * aborted transaction, but the driver commits them in the new
	 * one.
	 */
	ENTER_INNER_CONN_CS(self, func_cs_count);
#ifdef	_HANDLE_ENLIST_IN_DTC_
	/*
	 * SC_execute() refuses a statement while CC_is_dtc_aborted() is true.
	 * ResolveOneParam(), PGAPI_PutData() and convert_lo() call this
	 * function for a large object without calling SC_execute() first.
	 * Refuse here too, or the BEGIN starts a transaction on a connection
	 * whose distributed transaction MSDTC has aborted.
	 */
	if (CC_is_dtc_aborted(self))
	{
		CC_set_error(self, CONN_EXEC_ERROR, DTC_ABORTED_ERRMSG, __FUNCTION__);
		ret = FALSE;
	}
	else
#endif /* _HANDLE_ENLIST_IN_DTC_ */
	if (!CC_is_in_trans(self))
	{
		QResultClass *res = CC_send_query(self, bgncmd, NULL, 0, NULL);
		MYLOG(0, "  sending BEGIN!\n");

		ret = QR_command_maybe_successful(res);
		QR_Destructor(res);
	}
	CLEANUP_FUNC_CONN_CS(func_cs_count, self);

	return ret;
}

/*
 *	Used to commit a transaction.
 *	We are almost always in the middle of a transaction.
 */
char
CC_commit(ConnectionClass *self)
{
	char	ret = TRUE;
	if (CC_is_in_trans(self))
	{
		/*
		 * In autocommit mode, closing the last cursor sends the COMMIT
		 * along with the close, and any close may find that the
		 * connection is lost. Either ends the transaction, so finding
		 * none left to commit below does not mean that it was committed.
		 */
		if (!CC_is_in_error_trans(self) && !CC_close_eof_cursors(self))
			ret = FALSE;	/* QR_close() has set the error */
		else if (CONN_DOWN == self->status)
		{
			CC_set_error_if_not_set(self, CONNECTION_COMMUNICATION_ERROR,
									"Could not commit, the connection was lost",
									__FUNCTION__);
			ret = FALSE;
		}
		else if (CC_is_in_trans(self))
		{
			QResultClass *res = CC_send_query(self, cmtcmd, NULL, 0, NULL);
			MYLOG(0, "  sending COMMIT!\n");
			ret = QR_command_maybe_successful(res);
			/*
			 * COMMIT of a transaction that had already failed succeeds
			 * with the tag ROLLBACK: the work is gone all the same.
			 */
			if (ret && QR_command_rolled_back(res))
			{
				CC_set_error(self, CONN_EXEC_ERROR, "The transaction had failed and was rolled back instead of committed", __FUNCTION__);
				ret = FALSE;
			}
			else if (!ret && 0 == CC_get_errornumber(self))
				CC_set_error(self, CONN_EXEC_ERROR, "Could not commit the transaction", __FUNCTION__);
			QR_Destructor(res);
		}
	}

	return ret;
}

/*
 *	Used to cancel a transaction.
 *	We are almost always in the middle of a transaction.
 */
char
CC_abort(ConnectionClass *self)
{
	char	ret = TRUE;
	if (CC_is_in_trans(self))
	{
		QResultClass *res = CC_send_query(self, rbkcmd, NULL, 0, NULL);
		MYLOG(0, "  sending ABORT!\n");
		ret = QR_command_maybe_successful(res);
		QR_Destructor(res);
	}

	return ret;
}

/*
 * This is called by SQLSetConnectOption etc also.
 * Returns FALSE if the open transaction could not be committed; the mode
 * is changed all the same, as the transaction is gone either way.
 */
char
CC_set_autocommit(ConnectionClass *self, BOOL on)
{
	BOOL currsts = CC_is_in_autocommit(self);
	char	ret = TRUE;

	if ((on && currsts) ||
	    (!on && !currsts))
		return ret;
	MYLOG(0, " %d->%d\n", currsts, on);
	if (CC_is_in_trans(self))
		ret = CC_commit(self);
	if (on)
		self->transact_status |= CONN_IN_AUTOCOMMIT;
	else
		self->transact_status &= ~CONN_IN_AUTOCOMMIT;

	return ret;
}

/* Clear cached table info */
static void
CC_clear_col_info(ConnectionClass *self, BOOL destroy)
{
	if (self->col_info)
	{
		int	i;
		COL_INFO	*coli;

		for (i = 0; i < self->ntables; i++)
		{
			/* Going through COL_INFO cache table and releasing coli objects. */
			if (coli = self->col_info[i], NULL != coli)
			{
				MYLOG(0, "!!!refcnt %p:%d -> %d\n", coli, coli->refcnt, coli->refcnt - 1);
				coli->refcnt--;
				if (coli->refcnt <= 0)
				{
					/* Last reference to coli object disappeared. Now destroying it. */
					free_col_info_contents(coli);
					free(coli);
					self->col_info[i] = NULL;
				}
				else
				{
					/* coli object have another reference to it, so it will be destroyed somewhere else. */
					coli->acc_time = 0;
				}
			}
		}
		self->ntables = 0; /* Now we have cleared COL_INFO cached objects table. */
		if (destroy)
		{
			/* We destroying COL_INFO cache completely. */
			free(self->col_info);
			self->col_info = NULL;
			self->coli_allocated = 0;
		}
	}
}

static void
CC_set_locale_encoding(ConnectionClass *self, const char * encoding)
{
	char	*currenc = self->locale_encoding;

	if (encoding)
		self->locale_encoding = strdup(encoding);
	else
		self->locale_encoding = NULL;
	if (currenc)
		free(currenc);
}

static void
CC_determine_locale_encoding(ConnectionClass *self)
{
	const char *dbencoding = PQparameterStatus(self->pqconn, "client_encoding");
	const char *encoding;

	QLOG(0, "PQparameterStatus(%p, \"client_encoding\")=%s\n", self->pqconn, SAFE_STR(dbencoding));
	if (self->locale_encoding) /* already set */
                return;
	encoding = derive_locale_encoding(dbencoding);
	if (!encoding)
		encoding = "SQL_ASCII";
	CC_set_locale_encoding(self, encoding);
}

static void
CC_set_client_encoding(ConnectionClass *self, const char * encoding)
{
	char	*currenc = self->original_client_encoding;

	if (encoding)
	{
		self->original_client_encoding = strdup(encoding);
		self->ccsc = pg_CS_code(encoding);
	}
	else
	{
		self->original_client_encoding = NULL;
		self->ccsc = SQL_ASCII;
	}
	self->mb_maxbyte_per_char = pg_mb_maxlen(self->ccsc);
	if (currenc)
		free(currenc);
}

int
CC_send_client_encoding(ConnectionClass *self, const char * encoding)
{
	const char *dbencoding = PQparameterStatus(self->pqconn, "client_encoding");

	if (encoding && (!dbencoding || stricmp(encoding, dbencoding)))
	{
                char	query[64];
		QResultClass	*res;
		BOOL	cmd_success;

		SPRINTF_FIXED(query, "set client_encoding to '%s'", encoding);
		res = CC_send_query(self, query, NULL, 0, NULL);
		cmd_success = QR_command_maybe_successful(res);
		QR_Destructor(res);

		if (!cmd_success)
			return SQL_ERROR;
	}
	CC_set_client_encoding(self, encoding);

	return SQL_SUCCESS;
}

/*
 * Return the code of the encoding that the server reads the next query
 * in, which is the one to scan and escape SQL text with. It is not
 * always the one set at connection time (self->ccsc): SET, RESET,
 * DISCARD ALL and set_config() change the session's client_encoding, and
 * so do a rollback and the end of a function with a SET clause. The
 * server reports each change, and libpq keeps the value it reported.
 * Scanned in another encoding than the server's, a byte that is the
 * second byte of a character on one side can be a backslash on the other,
 * and the rest of a value leaves its literal.
 */
int
CC_get_client_encoding_code(const ConnectionClass *self)
{
	const char *encoding;
	int		code;
	int		entered = 0;

	/*
	 * libpq frees and replaces an entry of its list of settings whenever
	 * the server reports a new value, which any reply can carry. The
	 * thread that reads the reply is in the connection's critical section,
	 * while the callers of this function may hold only their statement's.
	 * So enter it while the list and the value found in it are read.
	 */
	ENTER_INNER_CONN_CS((ConnectionClass *) self, entered);
	encoding = self->pqconn ?
		PQparameterStatus(self->pqconn, "client_encoding") : NULL;
	/* not connected, or not reported */
	code = encoding ? pg_CS_code(encoding) : self->ccsc;
	LEAVE_INNER_CONN_CS(entered, (ConnectionClass *) self);
	return code;
}

/*
 * Return TRUE when the len bytes at str, in the client encoding ccsc, hold
 * a character that the server converts to an ASCII backslash on its way
 * into the database encoding. The server's conversion from SHIFT_JIS_2004
 * to UTF8 turns 0x81 0x5F into 0x5c. Its other default conversions into a
 * database encoding turn no one- or two-byte character into a backslash
 * or a quote. The driver reads 0x81 0x5F as one character and does not
 * double it, so in a literal where the server takes a backslash as an
 * escape, it escapes the byte after it, which can be the closing quote.
 * The scan stops at a NUL. An unknown database encoding counts as UTF8.
 */
BOOL
CC_has_backslash_character(const ConnectionClass *self, int ccsc,
						   const char *str, size_t len)
{
	const char *encoding;
	BOOL		utf8;
	int			entered = 0;
	encoded_str	encstr;
	size_t		i;

	if (SHIFT_JIS_2004 != ccsc)
		return FALSE;
	/*
	 * libpq can replace the setting while it is read, as the comment in
	 * CC_get_client_encoding_code() explains.
	 */
	ENTER_INNER_CONN_CS((ConnectionClass *) self, entered);
	encoding = self->pqconn ?
		PQparameterStatus(self->pqconn, "server_encoding") : NULL;
	utf8 = (NULL == encoding || UTF8 == pg_CS_code(encoding));
	LEAVE_INNER_CONN_CS(entered, (ConnectionClass *) self);
	if (!utf8)
		return FALSE;
	encoded_str_constr(&encstr, ccsc, str);
	for (i = 0; i < len && str[i]; i++)
	{
		encoded_nextchar(&encstr);
		/* the state is 2 at the first byte of a two-byte character */
		if (2 == ENCODE_STATUS(encstr) &&
			0x81 == (UCHAR) str[i] &&
			i + 1 < len && 0x5f == (UCHAR) str[i + 1])
			return TRUE;
	}
	return FALSE;
}

/*
 * Return TRUE when the server folds the unquoted identifier name, of len
 * bytes, in a way the driver can't: the name has a non-ASCII character and
 * the database encoding is single-byte. The server then folds accented
 * letters by its own locale, while IDENT_TOLOWER folds only A-Z. A name
 * the driver derives in that case can be a different table or column, so
 * the caller must leave it unresolved. An unknown database encoding counts
 * as single-byte.
 */
BOOL
CC_cannot_fold_identifier(const ConnectionClass *self, const char *name,
						  size_t len)
{
	const char *dbencoding;
	size_t		i;
	BOOL		ret;
	int			entered = 0;

	for (i = 0; i < len; i++)
		if ((UCHAR) name[i] >= 0x80)
			break;
	if (i == len)
		return FALSE;
	/*
	 * libpq can replace the setting while it is read, as the comment in
	 * CC_get_client_encoding_code() explains.
	 */
	ENTER_INNER_CONN_CS((ConnectionClass *) self, entered);
	dbencoding = self->pqconn ?
		PQparameterStatus(self->pqconn, "server_encoding") : NULL;
	ret = (!dbencoding || 1 == pg_mb_maxlen(pg_CS_code(dbencoding)));
	LEAVE_INNER_CONN_CS(entered, (ConnectionClass *) self);
	return ret;
}

/* This is called by SQLDisconnect also */
char
CC_cleanup(ConnectionClass *self, BOOL keepCommunication)
{
	int			i;
	StatementClass *stmt;
	DescriptorClass *desc;

	if (self->status == CONN_EXECUTING)
		return FALSE;

	MYLOG(0, "entering self=%p\n", self);

	ENTER_CONN_CS(self);
	/* Cancel an ongoing transaction */
	/* We are always in the middle of a transaction, */
	/* even if we are in auto commit. */
	{
		PGconn	   *pqconn;

		/*
		 * CC_send_cancel_request() reads pqconn under CONNLOCK from another
		 * thread, so it is cleared under that lock before it is finished.
		 */
		CONNLOCK_ACQUIRE(self);
		pqconn = self->pqconn;
		self->pqconn = NULL;
		CONNLOCK_RELEASE(self);
		if (pqconn)
		{
			QLOG(0, "PQfinish: %p\n", pqconn);
			PQfinish(pqconn);
		}
	}

	MYLOG(0, "after PQfinish\n");

	/* Detach all the stmts on this connection */
	for (i = 0; i < self->num_stmts; i++)
	{
		stmt = self->stmts[i];
		if (stmt)
		{
			QResultClass	*res;

			stmt->hdbc = NULL;	/* prevent any more dbase interactions */

			/*
			 * NULL out the conn pointer in results so they don't
			 * try to use the dead connection. The statement itself
			 * is NOT freed here — it will be freed later when the
			 * Driver Manager calls SQLFreeStmt(SQL_DROP).
			 */
			for (res = SC_get_Result(stmt); res; res = QR_nextr(res))
				res->conn = NULL;
			if (stmt->parsed)
				stmt->parsed->conn = NULL;

			self->stmts[i] = NULL;
		}
	}
	/*
	 * A detached statement cannot clear this pointer itself, and a pointer
	 * left here would make SC_execute() refuse every statement of the
	 * next session.
	 */
	self->need_data_autocommit_stmt = NULL;
	/*
	 * Detach all the descs on this connection. PGAPI_FreeDesc() may be
	 * freeing one of them on another thread, hence the connection lock.
	 */
	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_descs; i++)
	{
		desc = self->descs[i];
		if (desc)
		{
			DC_get_conn(desc) = NULL;	/* prevent any more dbase interactions */
			self->descs[i] = NULL;
		}
	}
	CONNLOCK_RELEASE(self);

	/* Check for translation dll */
#ifdef WIN32
	if (!keepCommunication && self->translation_handle)
	{
		FreeLibrary(self->translation_handle);
		self->translation_handle = NULL;
	}
#endif

	if (!keepCommunication)
	{
		self->status = CONN_NOT_CONNECTED;
		self->transact_status = CONN_IN_AUTOCOMMIT;
#ifdef	_HANDLE_ENLIST_IN_DTC_
		/* a new session is not part of the aborted transaction */
		CC_no_dtc_aborted(self);
#endif /* _HANDLE_ENLIST_IN_DTC_ */
		self->unnamed_prepared_stmt = NULL;
		/* a new session starts without the timeout the old one had */
		self->stmt_timeout_in_effect = 0;
		self->stmt_timeout_set_in_trans = 0;
	}
	if (!keepCommunication)
	{
		CC_conninfo_init(&(self->connInfo), CLEANUP_FOR_REUSE);
		if (self->original_client_encoding)
		{
			free(self->original_client_encoding);
			self->original_client_encoding = NULL;
		}
		if (self->locale_encoding)
		{
			free(self->locale_encoding);
			self->locale_encoding = NULL;
		}
		if (self->server_encoding)
		{
			free(self->server_encoding);
			self->server_encoding = NULL;
		}
	}
	/* Free cached table info */
	CC_clear_col_info(self, TRUE);
	if (self->num_discardp > 0 && self->discardp)
	{
		for (i = 0; i < self->num_discardp; i++)
			free(self->discardp[i]);
		self->num_discardp = 0;
	}
	if (self->discardp)
	{
		free(self->discardp);
		self->discardp = NULL;
	}

	LEAVE_CONN_CS(self);
	MYLOG(0, "leaving\n");
	return TRUE;
}


int
CC_set_translation(ConnectionClass *self)
{

#ifdef WIN32
	CSTR	func = "CC_set_translation";

	if (self->translation_handle != NULL)
	{
		FreeLibrary(self->translation_handle);
		self->translation_handle = NULL;
	}

	if (self->connInfo.translation_dll[0] == 0)
		return TRUE;

	self->translation_option = pg_atoi(self->connInfo.translation_option);
	self->translation_handle = LoadLibrary(self->connInfo.translation_dll);

	if (self->translation_handle == NULL)
	{
		CC_set_error(self, CONN_UNABLE_TO_LOAD_DLL, "Could not load the translation DLL.", func);
		return FALSE;
	}

	self->DataSourceToDriver
		= (DataSourceToDriverProc) GetProcAddress(self->translation_handle,
												"SQLDataSourceToDriver");

	self->DriverToDataSource
		= (DriverToDataSourceProc) GetProcAddress(self->translation_handle,
												"SQLDriverToDataSource");

	if (self->DataSourceToDriver == NULL || self->DriverToDataSource == NULL)
	{
		CC_set_error(self, CONN_UNABLE_TO_LOAD_DLL, "Could not find translation DLL functions.", func);
		return FALSE;
	}
#endif
	return TRUE;
}

#ifndef PG_DIAG_SEVERITY_NONLOCALIZED
#define PG_DIAG_SEVERITY_NONLOCALIZED 'V'
#endif

void
handle_pgres_error(ConnectionClass *self, const PGresult *pgres,
				   const char *comment,
				   QResultClass *res, BOOL error_not_a_notice)
{
	char	   *errseverity;
	char	   *errseverity_nonloc = NULL;
	char	   *errprimary = NULL;

	char	   *errdetail = NULL;
	char	   *errhint = NULL;
	char	   *errstatementposition = NULL;
	char	   *errinternalquery = NULL;
	char	   *errcontext = NULL;
	char	   *errschemaname = NULL;
	char	   *errtablename = NULL;
	char	   *errcolumnname = NULL;
	char	   *errdatatypename = NULL;

	char	   *errmsg = NULL;
	char	*sqlstate = NULL;
	int	level = MIN_LOG_LEVEL;

	int	display_error_level = (self->connInfo).optional_errors ? 3 : 1;
	PQExpBufferData	errbuf = {0};

	MYLOG(DETAIL_LOG_LEVEL, "entering\n");

	sqlstate = PQresultErrorField(pgres, PG_DIAG_SQLSTATE);
	if (res && pgres)
	{
		if (sqlstate)
			STRCPY_FIXED(res->sqlstate, sqlstate);
	}

	if (NULL == pgres &&
	    NULL == self->pqconn)
	{
		const char *errmsg = "The connection has been lost";

		MYLOG(0, "setting error message=%s\n", errmsg);
		QLOG(0, "\t%ssetting error message=%s\n", __FUNCTION__, errmsg);
		if (CC_get_errornumber(self) <= 0)
			CC_set_error(self, CONNECTION_COMMUNICATION_ERROR, errmsg, comment);
		if (res)
		{
			QR_set_rstatus(res, PORES_FATAL_ERROR);
			QR_set_message(res, errmsg);
		}
		goto cleanup;
	}
	/*
	 * The full message with details and context and everything could
	 * be obtained with PQresultErrorMessage(). I think that would be
	 * more user-friendly, but for now, construct a message with
	 * severity and primary message, which is backwards compatible.
	 */
	errseverity = PQresultErrorField(pgres, PG_DIAG_SEVERITY);
	if (PG_VERSION_GE(self, 9.6))
	{
		errseverity_nonloc = PQresultErrorField(pgres, PG_DIAG_SEVERITY_NONLOCALIZED);
		MYLOG(0, "PG_DIAG_SEVERITY_NONLOCALIZED=%s\n", SAFE_STR(errseverity_nonloc));
	}
	if (!error_not_a_notice)
	{
		if (errseverity_nonloc)
		{
			if (stricmp(errseverity_nonloc, "NOTICE") != 0)
				level = 1;
		}
		else if (errseverity)
		{
			if (stricmp(errseverity, "NOTICE") != 0)
				level = 1;
		}
	}
	errprimary = PQresultErrorField(pgres, PG_DIAG_MESSAGE_PRIMARY);
	if (errseverity_nonloc)
		QLOG(level, "\t%s(%s) %s '%s'\n", errseverity_nonloc, SAFE_STR(errseverity), SAFE_STR(sqlstate), SAFE_STR(errprimary));
	else
		QLOG(level, "\t(%s) %s '%s'\n", SAFE_STR(errseverity), SAFE_STR(sqlstate), SAFE_STR(errprimary));
	if (errprimary == NULL)
	{
		/* Hmm. got no primary message. Check if there's a connection error */
		if (self->pqconn)
			errprimary = PQerrorMessage(self->pqconn);

		if (errprimary == NULL)
			errprimary = "no error information";
	}
	else if (display_error_level > 0)
	{
		errdetail = PQresultErrorField(pgres, PG_DIAG_MESSAGE_DETAIL);
		errhint = PQresultErrorField(pgres, PG_DIAG_MESSAGE_HINT);
		errstatementposition = PQresultErrorField(pgres, PG_DIAG_STATEMENT_POSITION);
		errinternalquery = PQresultErrorField(pgres, PG_DIAG_INTERNAL_POSITION);
		errcontext = PQresultErrorField(pgres, PG_DIAG_CONTEXT);
		errschemaname = PQresultErrorField(pgres, PG_DIAG_SCHEMA_NAME);
		errtablename = PQresultErrorField(pgres, PG_DIAG_TABLE_NAME);
		errcolumnname = PQresultErrorField(pgres, PG_DIAG_COLUMN_NAME);
		errdatatypename = PQresultErrorField(pgres, PG_DIAG_DATATYPE_NAME);
	}
	initPQExpBuffer(&errbuf);
	if (errseverity && errprimary)
	{
		printfPQExpBuffer(&errbuf, "%s: %s", errseverity, errprimary);
		if (display_error_level > 0 && errdetail)
			appendPQExpBuffer(&errbuf, "\nDETAIL: %s", errdetail);
		if (display_error_level > 1)
		{
			if (errhint)
				appendPQExpBuffer(&errbuf, "\nHINT: %s", errhint);
		}
		if (display_error_level > 2)
		{
			if (errstatementposition)
				appendPQExpBuffer(&errbuf, "\nSTATEMENT_POSITION: %s", errstatementposition);
			if (errinternalquery)
				appendPQExpBuffer(&errbuf, "\nINTERNAL_QUERY: %s", errinternalquery);
			if (errcontext)
				appendPQExpBuffer(&errbuf, "\nCONTEXT: %s", errcontext);
			if (errschemaname)
				appendPQExpBuffer(&errbuf, "\nSCHEMA_NAME: %s", errschemaname);
			if (errtablename)
				appendPQExpBuffer(&errbuf, "\nTABLE_NAME: %s", errtablename);
			if (errcolumnname)
				appendPQExpBuffer(&errbuf, "\nCOLUMN_NAME: %s", errcolumnname);
			if (errdatatypename)
				appendPQExpBuffer(&errbuf, "\nDATATYPE_NAME :%s", errdatatypename);
		}
		errmsg = errbuf.data;
	}
	if (errmsg == NULL)
		errmsg = errprimary;

	if (!error_not_a_notice) /* warning, notice, log etc */
	{
		MYLOG(0, "notice message %s\n", errmsg);
		if (res)
		{
			if (QR_command_successful(res))
				QR_set_rstatus(res, PORES_NONFATAL_ERROR); /* notice or warning */
			QR_add_notice(res, errmsg);  /* will dup this string */
		}
		goto cleanup;
	}

	MYLOG(0, "error message=%s(" FORMAT_SIZE_T ")\n", errmsg, strlen(errmsg));

	if (res)
	{
		QR_set_rstatus(res, PORES_FATAL_ERROR); /* error or fatal */
		if (errmsg[0])
			QR_set_message(res, errmsg);
		QR_set_aborted(res, TRUE);
	}

	/*
	 *	If the error is continuable after rollback?
	 */
	if (PQstatus(self->pqconn) == CONNECTION_BAD)
	{
		CC_set_errornumber(self, CONNECTION_COMMUNICATION_ERROR);
		CC_on_abort(self, CONN_DEAD); /* give up the connection */
	}
	else if ((errseverity_nonloc && strcmp(errseverity_nonloc, "FATAL") == 0) ||
		(NULL == errseverity_nonloc && errseverity && strcmp(errseverity, "FATAL") == 0)) /* no */
	{
		CC_set_errornumber(self, CONNECTION_SERVER_REPORTED_SEVERITY_FATAL);
		CC_on_abort(self, CONN_DEAD); /* give up the connection */
	}
	else /* yes */
	{
		CC_set_errornumber(self, CONNECTION_SERVER_REPORTED_SEVERITY_ERROR);
		if (CC_is_in_trans(self))
			CC_set_in_error_trans(self);
	}

cleanup:
	if (!PQExpBufferDataBroken(errbuf))
		termPQExpBuffer(&errbuf);
	/*
	 * Notices are delivered by libpq through receive_libpq_notice() while
	 * PQgetResult() is still running on the connection. Updating the
	 * transaction status there may send further queries (CC_on_abort(),
	 * CC_on_commit()) and even PQfinish() the PGconn libpq is working on,
	 * so only do it for errors, which are handled after libpq has returned.
	 */
	if (error_not_a_notice)
		LIBPQ_update_transaction_status(self);
}

void
receive_libpq_notice(void *arg, const PGresult *pgres)
{
	if (arg != NULL)
	{
		notice_receiver_arg *nrarg = (notice_receiver_arg *) arg;

		if (NULL != nrarg->stmt)
			nrarg->stmt->has_notice = 1;
		handle_pgres_error(nrarg->conn, pgres, nrarg->comment, nrarg->res, FALSE);
	}
}

static char CC_initial_log(ConnectionClass *self, const char *func)
{
	const ConnInfo	*ci = &self->connInfo;
	char	*encoding, vermsg[128];

	snprintf(vermsg, sizeof(vermsg), "Driver Version='%s'"
#ifdef	WIN32
		" linking %d"
#ifdef	_MT
#ifdef	_DLL
		" dynamic"
#else
		" static"
#endif /* _DLL */
		" Multithread"
#else
		" Singlethread"
#endif /* _MT */
#ifdef	_DEBUG
		" Debug"
#endif /* DEBUG */
		" library"
#endif /* WIN32 */
		"\n", POSTGRESDRIVERVERSION
#ifdef	_MSC_VER
		, _MSC_VER
#endif /* _MSC_VER */
		);
	QLOG(0, "%s", vermsg);
	MYLOG(DETAIL_LOG_LEVEL, "Global Options: fetch=%d, unknown_sizes=%d, max_varchar_size=%d, max_longvarchar_size=%d\n",
		 ci->drivers.fetch_max,
		 ci->drivers.unknown_sizes,
		 ci->drivers.max_varchar_size,
		 ci->drivers.max_longvarchar_size);
	MYLOG(DETAIL_LOG_LEVEL, "                unique_index=%d, use_declarefetch=%d\n",
		 ci->drivers.unique_index,
		 ci->drivers.use_declarefetch);
	MYLOG(DETAIL_LOG_LEVEL, "                text_as_longvarchar=%d, unknowns_as_longvarchar=%d, bools_as_char=%d NAMEDATALEN=%d\n",
		 ci->drivers.text_as_longvarchar,
		 ci->drivers.unknowns_as_longvarchar,
		 ci->drivers.bools_as_char,
		 TABLE_NAME_STORAGE_LEN);

	if (NULL == self->locale_encoding)
	{
		encoding = check_client_encoding(self, ci->conn_settings);
		CC_set_locale_encoding(self, encoding);
		MYLOG(DETAIL_LOG_LEVEL, "                extra_systable_prefixes='%s', conn_settings='%s' conn_encoding='%s'\n",
			ci->drivers.extra_systable_prefixes,
			PRINT_NAME(ci->conn_settings),
			encoding ? encoding : "");
		if (encoding)
			free(encoding);
	}
	if (self->status == CONN_DOWN)
	{
		CC_set_error_if_not_set(self, CONN_OPENDB_ERROR, "Connection broken.", func);
		return 0;
	}
	else if (self->status != CONN_NOT_CONNECTED)
	{
		CC_set_error_if_not_set(self, CONN_OPENDB_ERROR, "Already connected.", func);
		return 0;
	}

	MYLOG(0, "DSN = '%s', server = '%s', port = '%s', database = '%s', username = '%s', password='%s'\n", ci->dsn, ci->server, ci->port, ci->database, ci->username, NAME_IS_VALID(ci->password) ? REDACTED_CONNINFO_VALUE : "");

	return 1;
}

static int handle_show_results(const QResultClass *res);
#define	TRANSACTION_ISOLATION "transaction_isolation"
#define	ISOLATION_SHOW_QUERY "show " TRANSACTION_ISOLATION

static int LIBPQ_connect(ConnectionClass *self);
static char
LIBPQ_CC_connect(ConnectionClass *self, char *salt_para)
{
	int		ret;
	CSTR		func = "LIBPQ_CC_connect";
	QResultClass	*res;

	MYLOG(0, "entering...\n");

	if (0 == CC_initial_log(self, func))
		return 0;

	if (ret = LIBPQ_connect(self), ret <= 0)
		return ret;

	/* Check current DateStyle first */
	res = CC_send_query(self, "SHOW DateStyle;", NULL, READ_ONLY_QUERY, NULL);
	if (QR_command_maybe_successful(res))
	{

		/*
		 * The server decides how many columns and rows the reply has;
		 * check them before reading column 0 of row 0.
		 */
		if (res->command && (stricmp(res->command, "SHOW") == 0) 
			&& QR_NumResultCols(res) > 0
			&& QR_get_num_cached_tuples(res) > 0
			&& (strcmp(QR_get_fieldname(res, 0), "DateStyle") == 0)){
			const char * datestyle = QR_get_value_backend_text(res, 0, 0);
			/* Only set DateStyle if it's not already ISO */
			if (datestyle && (strncmp(datestyle, "ISO", 3) != 0))
			{
				QR_Destructor(res);
				res = CC_send_query(self, "SET DateStyle = 'ISO';" ISOLATION_SHOW_QUERY, NULL, READ_ONLY_QUERY, NULL);
			}
			else
			{
				QR_Destructor(res);
				res = CC_send_query(self, ISOLATION_SHOW_QUERY, NULL, READ_ONLY_QUERY, NULL);
			}
		}
	}

	if (QR_command_maybe_successful(res))
	{
		handle_show_results(res);
		ret = 1;
	}
	else
		ret = 0;
	QR_Destructor(res);

	return ret;
}

char
CC_connect(ConnectionClass *self, char *salt_para)
{
	ConnInfo *ci = &(self->connInfo);
	CSTR	func = "CC_connect";
	char		ret, *saverr = NULL, retsend;
	const char	*errmsg = NULL, *setting;

	MYLOG(0, "entering...sslmode=%s\n", self->connInfo.sslmode);

	/*
	 * copy_setting() cuts a value that is too long for its field. Refuse
	 * to connect with a cut value: it can be the name of a different
	 * data source, server, port, database or role from the one that the
	 * application asked for.
	 */
	if (NULL != (setting = too_long_setting(ci)))
	{
		char	emsg[64];

		SPRINTF_FIXED(emsg, "The value of %s is too long", setting);
		CC_set_error(self, CONN_OPENDB_ERROR, emsg, func);
		return 0;
	}

	ret = LIBPQ_CC_connect(self, salt_para);
	if (ret <= 0)
		return ret;

	CC_set_translation(self);

	/*
	 * Send any initial settings
	 */

	/*
	 * Since these functions allocate statements, and since the connection
	 * is not established yet, it would violate odbc state transition
	 * rules.  Therefore, these functions call the corresponding local
	 * function instead.
	 */

	/* Per Datasource settings */
	retsend = CC_send_settings(self, GET_NAME(self->connInfo.conn_settings));
	if (CONN_DOWN == self->status)
	{
		ret = 0;
		goto cleanup;
	}

	if (CC_get_errornumber(self) > 0 &&
	    NULL != (errmsg = CC_get_errormsg(self)))
		saverr = strdup(errmsg);
	CC_clear_error(self);			/* clear any error */

	if (!SQL_SUCCEEDED(CC_lookup_lo(self)))	/* a hack to get the oid of our large object oid type */
	{
		ret = 0;
		goto cleanup;
	}

	/*
	 *		Multibyte handling
	 *
	 *	Send 'UTF8' when required Unicode behavior, otherwise send
	 *	locale encodings.
	 */
	CC_clear_error(self);
	CC_determine_locale_encoding(self); /* determine the locale_encoding */
#ifdef UNICODE_SUPPORT
	if (CC_is_in_unicode_driver(self))
	{
		if (!SQL_SUCCEEDED(CC_send_client_encoding(self, "UTF8")))
		{
			ret = 0;
			goto cleanup;
		}
	}
	else	/* for unicode drivers require ANSI behavior */
#endif /* UNICODE_SUPPORT */
	{
		if (!SQL_SUCCEEDED(CC_send_client_encoding(self, self->locale_encoding)))
		{
			ret = 0;
			goto cleanup;
		}
	}

	CC_clear_error(self);
	if (self->server_isolation != self->isolation)
		if (!CC_set_transact(self, self->isolation))
		{
			ret = 0;
			goto cleanup;
		}

	ci_updatable_cursors_set(ci);

	if (CC_get_errornumber(self) > 0)
		CC_clear_error(self);		/* clear any initial command errors */
	self->status = CONN_CONNECTED;
	if (CC_is_in_unicode_driver(self)
	    && (CC_is_in_ansi_app(self) || 0 < ci->bde_environment))
		self->unicode |= CONN_DISALLOW_WCHAR;
MYLOG(0, "conn->unicode=%d Client Encoding='%s' (Code %d)\n", self->unicode, self->original_client_encoding, self->ccsc);
	ret = 1;

cleanup:
	MYLOG(0, "leaving...%d\n", ret);
	if (NULL != saverr)
	{
		if (ret > 0 && CC_get_errornumber(self) <= 0)
			CC_set_error(self, -1, saverr, func);
		free(saverr);
	}
	if (1 == ret && FALSE == retsend)
		ret = 2;

	return ret;
}


char
CC_add_statement(ConnectionClass *self, StatementClass *stmt)
{
	int	i;
	char	ret = TRUE;

	MYLOG(0, "self=%p, stmt=%p\n", self, stmt);

	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (!self->stmts[i])
		{
			stmt->hdbc = self;
			self->stmts[i] = stmt;
			break;
		}
	}

	if (i >= self->num_stmts) /* no more room -- allocate more memory */
	{
		StatementClass **newstmts;
		Int2 new_num_stmts;

		new_num_stmts = STMT_INCREMENT + self->num_stmts;

		if (new_num_stmts > 0)
			newstmts = (StatementClass **)
				realloc(self->stmts, sizeof(StatementClass *) * new_num_stmts);
		else
			newstmts = NULL; /* num_stmts overflowed */
		if (!newstmts)
			ret = FALSE;
		else
		{
			self->stmts = newstmts;
			pg_memset(&self->stmts[self->num_stmts], 0, sizeof(StatementClass *) * STMT_INCREMENT);

			stmt->hdbc = self;
			self->stmts[self->num_stmts] = stmt;

			self->num_stmts = new_num_stmts;
		}
	}
	CONNLOCK_RELEASE(self);

	return ret;
}

/*
 *	Return a number that is unique within this connection, to build the
 *	names of the objects the driver creates on the server (prepared
 *	statements, cursors).  Never use an address for that: the names are
 *	sent to the server and would disclose the layout of our memory.
 */
UInt4
CC_get_name_serial(ConnectionClass *self)
{
	UInt4	serial;

	CONNLOCK_ACQUIRE(self);
	serial = ++self->name_serial;
	CONNLOCK_RELEASE(self);

	return serial;
}

static void
CC_set_error_statements(ConnectionClass *self)
{
	int	i;

	MYLOG(0, "entering self=%p\n", self);

	for (i = 0; i < self->num_stmts; i++)
	{
		if (NULL != self->stmts[i])
			SC_ref_CC_error(self->stmts[i]);
	}
}


char
CC_remove_statement(ConnectionClass *self, StatementClass *stmt)
{
	int	i;
	char	ret = FALSE;

	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (self->stmts[i] == stmt && stmt->status != STMT_EXECUTING)
		{
			self->stmts[i] = NULL;
			ret = TRUE;
			break;
		}
	}
	CONNLOCK_RELEASE(self);

	return ret;
}

char CC_get_escape(const ConnectionClass *self)
{
	const char	   *scf;
	static const ConnectionClass *conn = NULL;
	char		escape;
	int			entered = 0;

	/*
	 * libpq can replace the setting while it is read, as the comment in
	 * CC_get_client_encoding_code() explains.
	 */
	ENTER_INNER_CONN_CS((ConnectionClass *) self, entered);
	scf = PQparameterStatus(self->pqconn, "standard_conforming_strings");
	if (self != conn)
	{
		QLOG(0, "PQparameterStatus(%p, \"standard_conforming_strings\")=%s\n", self->pqconn, SAFE_STR(scf));
		conn = self;
	}
	if (scf == NULL)
	{
		/*
		 * A pre-8.2 server, which is before the setting was reported, or a
		 * server or proxy that doesn't report it. Either may treat a
		 * backslash in a literal as an escape, so double it: a value the
		 * driver leaves undoubled can end the literal and have the rest of
		 * it read as SQL. A doubled backslash is right whatever the
		 * setting is as long as the literal carries the E prefix, which
		 * CC_can_write_literal_extension() decides.
		 */
		escape = ESCAPE_IN_LITERAL;
	}
	else if (strcmp(scf, "on") != 0)
		escape = ESCAPE_IN_LITERAL;
	else
		escape = '\0';
	LEAVE_INNER_CONN_CS(entered, (ConnectionClass *) self);
	return escape;
}

/*
 * Return TRUE when a literal this connection sends may carry the E prefix,
 * which keeps a doubled backslash in it standing for one backslash
 * whatever standard_conforming_strings is set to.
 *
 * The server has taken E'' since 8.1. A server that reports no version at
 * all leaves pg_version_major 0, and that is not one of those older
 * servers: every real one reports its version, while something that
 * reports neither the version nor standard_conforming_strings is a proxy
 * in front of a server new enough to have both. Writing the prefix there
 * is what keeps the doubled backslash from reaching the table as two.
 */
BOOL
CC_can_write_literal_extension(const ConnectionClass *self)
{
	return PG_VERSION_GE(self, 8.1) || 0 == self->pg_version_major;
}

/*
 * The prefix a literal needs when the driver has doubled the backslashes
 * inside it: "E", under which a doubled backslash stands for one backslash
 * whatever standard_conforming_strings is set to. Empty when the driver
 * leaves backslashes alone, and when the server cannot take the prefix.
 *
 * Every literal built from identifierEscape() or simpleCatalogEscape()
 * carries this, since those double the backslash whenever
 * CC_get_escape() asks for it. gen_opestr() writes the prefix into the
 * catalog operators for the same reason.
 */
const char *
CC_literal_prefix(const ConnectionClass *self)
{
	if (0 != CC_get_escape(self) && CC_can_write_literal_extension(self))
		return "E";
	return NULL_STRING;
}


int	CC_get_max_idlen(ConnectionClass *self)
{
	int	len = self->max_identifier_length;

	if  (len < 0)
	{
		QResultClass	*res;

		res = CC_send_query(self, "show max_identifier_length", NULL, READ_ONLY_QUERY, NULL);
		if (QR_command_maybe_successful(res) &&
		    QR_NumResultCols(res) > 0 &&
		    QR_get_num_cached_tuples(res) > 0 &&
		    NULL != QR_get_value_backend_text(res, 0, 0))
			len = self->max_identifier_length = QR_get_value_backend_int(res, 0, 0, NULL);
		QR_Destructor(res);
	}
MYLOG(0, "max_identifier_length=%d\n", len);
	return len < 0 ? 0 : len;
}

static SQLINTEGER
isolation_str_to_enum(const char *str_isolation)
{
	SQLINTEGER	isolation = 0;

	if (strnicmp(str_isolation, "seri", 4) == 0)
		isolation = SQL_TXN_SERIALIZABLE;
	else if (strnicmp(str_isolation, "repe", 4) == 0)
		isolation = SQL_TXN_REPEATABLE_READ;
	else if (strnicmp(str_isolation, "read com", 8) == 0)
		isolation = SQL_TXN_READ_COMMITTED;
	else if (strnicmp(str_isolation, "read unc", 8) == 0)
		isolation = SQL_TXN_READ_UNCOMMITTED;

	return isolation;
}

static int handle_show_results(const QResultClass *res)
{
	int			count = 0;
	const QResultClass	*qres;
	ConnectionClass		*conn = QR_get_conn(res);

	for (qres = res; qres; qres = QR_nextr(qres))
	{
		if (!qres->command ||
		    stricmp(qres->command, "SHOW") != 0)
			continue;
		/* the server decides how many columns and rows the reply has */
		if (QR_NumResultCols(qres) < 1 ||
		    QR_get_num_cached_tuples(qres) < 1 ||
		    NULL == QR_get_value_backend_text(qres, 0, 0))
			continue;
		if (strcmp(QR_get_fieldname(qres, 0), TRANSACTION_ISOLATION) == 0)
		{
			conn->server_isolation = isolation_str_to_enum(QR_get_value_backend_text(qres, 0, 0));
			MYLOG(0, "isolation " FORMAT_UINTEGER " to be " FORMAT_UINTEGER "\n", conn->server_isolation, conn->isolation);
			if (0 == conn->isolation)
				conn->isolation = conn->server_isolation;
			if (0 == conn->default_isolation)
				conn->default_isolation = conn->server_isolation;
			count++;
		}
	}

	return count;
}
/*
 *	This function may not be called as long as ISOLATION_SHOW_QUERY is
 *	issued in LIBPQ_CC_connect.
 */
SQLUINTEGER	CC_get_isolation(ConnectionClass *self)
{
	SQLUINTEGER	isolation = 0;
	QResultClass	*res;

	res = CC_send_query(self, ISOLATION_SHOW_QUERY, NULL, READ_ONLY_QUERY, NULL);
	if (QR_command_maybe_successful(res))
	{
		handle_show_results(res);
		isolation = self->server_isolation;
	}
	QR_Destructor(res);
MYLOG(0, "isolation=" FORMAT_UINTEGER "\n", isolation);
	return isolation;
}

void
CC_set_error(ConnectionClass *self, int number, const char *message, const char *func)
{
	CONNLOCK_ACQUIRE(self);
	if (self->__error_message)
		free(self->__error_message);
	self->__error_number = number;
	self->__error_message = message ? strdup(message) : NULL;
	if (0 != number)
		CC_set_error_statements(self);
	if (func && number != 0)
		CC_log_error(func, "", self);
	CONNLOCK_RELEASE(self);
}


void
CC_set_errormsg(ConnectionClass *self, const char *message)
{
	CONNLOCK_ACQUIRE(self);
	if (self->__error_message)
		free(self->__error_message);
	self->__error_message = message ? strdup(message) : NULL;
	CONNLOCK_RELEASE(self);
}


char
CC_get_error(ConnectionClass *self, int *number, char **message)
{
	int			rv;

	MYLOG(0, "entering\n");

	CONNLOCK_ACQUIRE(self);

	/*
	 * Hand back a copy: another thread may replace and free the message
	 * as soon as the lock is released. The caller frees it.
	 */
	if (CC_get_errornumber(self))
	{
		*number = CC_get_errornumber(self);
		*message = CC_get_errormsg(self) ? strdup(CC_get_errormsg(self)) : NULL;
	}
	rv = (CC_get_errornumber(self) != 0);

	CONNLOCK_RELEASE(self);

	MYLOG(0, "leaving\n");

	return rv;
}


/*
 *	In autocommit mode, closing the last cursor commits the transaction,
 *	see QR_close(). Returns FALSE if a close failed and the connection is
 *	not in a transaction after it.
 *
 * CC_close_eof_cursors(), CC_clear_cursors(), CC_mark_cursors_doubtful(),
 * CC_cursor_count() and ProcessRollback() go through the results of
 * every statement of the connection, and some of them close the cursors
 * they find. Another thread can be in a call on one of those statements
 * at the same time. The statements' own locks do not prevent that. The
 * connection's cs does: these functions run under it, and a statement
 * takes it to close a cursor of its results and to destroy or replace
 * them (see SC_set_Result()). cs is taken before slock, as in
 * CC_send_query_append().
 */
static BOOL CC_close_eof_cursors(ConnectionClass *self)
{
	int	i;
	int	func_cs_count = 0;
	BOOL	ret = TRUE;
	StatementClass	*stmt;
	QResultClass	*res;

	if (!self->ncursors)
		return ret;
	ENTER_INNER_CONN_CS(self, func_cs_count);
	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (stmt = self->stmts[i], NULL == stmt)
			continue;
		for (res = SC_get_Result(stmt); res; res = QR_nextr(res))
		{
			/*
			 * For a result with added rows (ad_count or ad_alloc is not
			 * 0), QR_get_num_cached_tuples() does not show whether the
			 * cache holds the whole result, see mark_cursor_lost(). Such
			 * a result keeps its cursor.
			 */
			if (NULL != QR_get_cursor(res) &&
			    QR_is_withhold(res) &&
			    QR_once_reached_eof(res) &&
			    0 == res->ad_count && 0 == res->ad_alloc)
			{
				if (QR_get_num_cached_tuples(res) >= QR_get_num_total_tuples(res) ||
					SQL_CURSOR_FORWARD_ONLY == stmt->options.cursor_type)
				{
					/*
					 * A failed close that left the transaction open did
					 * not try to commit; CC_commit() sends the COMMIT.
					 */
					if (!QR_close(res) && !CC_is_in_trans(self))
						ret = FALSE;
				}
			}
		}
	}
	CONNLOCK_RELEASE(self);
	CLEANUP_FUNC_CONN_CS(func_cs_count, self);
	return ret;
}

/*
 * A block-fetched result whose cursor is closed before all its rows were
 * cached keeps only one block, which the fetch and positioned-update code
 * would take for the whole result. Mark it so that PGAPI_Fetch(),
 * PGAPI_ExtendedFetch(), PGAPI_GetData(), PGAPI_SetPos() and
 * PGAPI_BulkOperations() fail on it, which is what
 * SQL_CURSOR_ROLLBACK_BEHAVIOR announces as SQL_CB_CLOSE. A result of
 * SQLExecDirect() or SQLExecute() is declared WITH HOLD and is not
 * reached from CC_on_commit(). So a commit does not mark such a
 * result. This matches SQL_CB_PRESERVE, the value that the
 * driver reports for SQL_CURSOR_COMMIT_BEHAVIOR.
 *
 * A forward-only cursor that has reached EOF has every row that it can
 * fetch in the cache, so its result stays usable.
 *
 * A result with added rows (ad_count or ad_alloc above 0) is always
 * marked. The number of cached rows does not show whether such a result
 * is cached in full. SC_pos_newload() and QR_next_tuple() append added
 * rows to the cache while they fit, so the number of cached rows can
 * reach QR_get_num_total_read() although the cache starts after the
 * first row or holds only some of the added rows. The rollback that
 * closes the cursor also undoes the inserts, but UndoRollback() runs
 * after the cursor is gone and leaves the rows in the cache and in
 * ad_count, which SC_pos_newload() uses to place the key of the next
 * added row. ROLLBACK TO SAVEPOINT takes added rows out of ad_count but
 * not out of the cache; ad_alloc stays set and shows that there were
 * some.
 */
static void mark_cursor_lost(const StatementClass *stmt, QResultClass *res)
{
	if (res->ad_count > 0 || res->ad_alloc > 0 ||
	    !(QR_once_reached_eof(res) &&
	      (QR_get_num_cached_tuples(res) >= QR_get_num_total_read(res) ||
	       SQL_CURSOR_FORWARD_ONLY == stmt->options.cursor_type)))
		QR_set_cursor_lost(res);
}

static void CC_clear_cursors(ConnectionClass *self, BOOL on_abort)
{
	int	i;
	StatementClass	*stmt;
	QResultClass	*res;

	if (!self->ncursors)
		return;
	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (stmt = self->stmts[i], NULL == stmt)
			continue;
		/*
		 * Every result in the chain may own a cursor of its own
		 * (e.g. one per refcursor with FetchRefcursors), so walk
		 * the whole chain, not just the first result.
		 */
		for (res = SC_get_Result(stmt); res; res = QR_nextr(res))
		{
			if (NULL == QR_get_cursor(res))
				continue;
			/*
			 * non-holdable cursors are automatically closed
			 * at commit time.
			 * all non-permanent cursors are automatically closed
			 * at rollback time.
			 */
			if ((on_abort && !QR_is_permanent(res)) ||
				!QR_is_withhold(res))
			{
				QR_on_close_cursor(res);
				mark_cursor_lost(stmt, res);
			}
			else if (!QR_is_permanent(res))
			{
				QResultClass	*wres;
				char	cmd[64];

				if (QR_needs_survival_check(res))
				{
					SPRINTF_FIXED(cmd, "MOVE 0 in \"%s\"", QR_get_cursor(res));
					CONNLOCK_RELEASE(self);
					wres = CC_send_query(self, cmd, NULL, ROLLBACK_ON_ERROR | IGNORE_ABORT_ON_CONN | READ_ONLY_QUERY, NULL);
					QR_set_no_survival_check(res);
					if (QR_command_maybe_successful(wres) &&
					    CONN_ERROR_IGNORED != CC_get_errornumber(self))
						QR_set_permanent(res);
					else
					{
						QR_set_cursor(res, NULL);
						mark_cursor_lost(stmt, res);
					}
					QR_Destructor(wres);
					CONNLOCK_ACQUIRE(self);
MYLOG(DETAIL_LOG_LEVEL, "%p->permanent -> %d %p\n", res, QR_is_permanent(res), QR_get_cursor(res));
				}
				else
					QR_set_permanent(res);
			}
		}
	}
	CONNLOCK_RELEASE(self);
}

static void CC_mark_cursors_doubtful(ConnectionClass *self)
{
	int	i;
	StatementClass	*stmt;
	QResultClass	*res;

	if (!self->ncursors)
		return;
	CONNLOCK_ACQUIRE(self);
	for (i = 0; i < self->num_stmts; i++)
	{
		if (stmt = self->stmts[i], NULL == stmt)
			continue;
		for (res = SC_get_Result(stmt); res; res = QR_nextr(res))
		{
			if (NULL != QR_get_cursor(res) &&
			    !QR_is_permanent(res))
				QR_set_survival_check(res);
		}
	}
	CONNLOCK_RELEASE(self);
}

void	CC_on_commit(ConnectionClass *conn)
{
	if (conn->on_commit_in_progress)
		return;
	conn->on_commit_in_progress = 1;
	CONNLOCK_ACQUIRE(conn);
	if (CC_is_in_trans(conn))
	{
		CC_set_no_trans(conn);
		CC_set_no_manual_trans(conn);
	}
	/*
	 * A SET statement_timeout issued inside the transaction is undone by
	 * a ROLLBACK and kept by a COMMIT, and this is reached for both:
	 * every clean transition to idle comes here, including the one
	 * CC_abort() relies on. There is no way to tell them apart from
	 * here, so the server-side value must be treated as unknown. Any
	 * guess can disagree with the server, and SC_apply_query_timeout()
	 * skips the SET a statement needs whenever its timeout equals the
	 * wrong guess.
	 */
	if (conn->stmt_timeout_set_in_trans)
	{
		conn->stmt_timeout_in_effect = STMT_TIMEOUT_UNKNOWN;
		conn->stmt_timeout_set_in_trans = 0;
	}
	CC_svp_init(conn);
	CC_start_stmt(conn);
	CC_clear_cursors(conn, FALSE);
	CONNLOCK_RELEASE(conn);
	CC_discard_marked_objects(conn);
	CONNLOCK_ACQUIRE(conn);
	if (conn->result_uncommitted)
	{
		CONNLOCK_RELEASE(conn);
		ProcessRollback(conn, FALSE, FALSE);
		CONNLOCK_ACQUIRE(conn);
		conn->result_uncommitted = 0;
	}
	CONNLOCK_RELEASE(conn);
	conn->on_commit_in_progress = 0;
}
void	CC_on_abort(ConnectionClass *conn, unsigned int opt)
{
	BOOL	set_no_trans = FALSE;

MYLOG(0, "entering opt=%x\n", opt);
	CONNLOCK_ACQUIRE(conn);
	if (0 != (opt & CONN_DEAD)) /* CONN_DEAD implies NO_TRANS also */
		opt |= NO_TRANS;
	if (CC_is_in_trans(conn))
	{
		if (0 != (opt & NO_TRANS))
		{
			CC_set_no_trans(conn);
			CC_set_no_manual_trans(conn);
			set_no_trans = TRUE;
#ifdef	_HANDLE_ENLIST_IN_DTC_
			/*
			 * The work of the global transaction on this session is
			 * gone, and a later statement starts a local transaction
			 * that the global transaction must not commit. A rollback
			 * of a transaction that began with the current statement
			 * discards only that statement, as a ROLLBACK TO SAVEPOINT
			 * does, so the later statements are the work of the
			 * global transaction. A lost session cannot run them, and
			 * its vote must be no.
			 */
			if (CC_is_in_global_trans(conn) &&
				(0 != (opt & CONN_DEAD) || !CC_stmt_began_trans(conn)))
				CC_set_dtc_rolled_back(conn);
#endif /* _HANDLE_ENLIST_IN_DTC_ */
			/* the ROLLBACK also undid SET statement_timeout */
			if (conn->stmt_timeout_set_in_trans)
			{
				conn->stmt_timeout_in_effect = conn->stmt_timeout_before_trans;
				conn->stmt_timeout_set_in_trans = 0;
			}
		}
	}
	CC_svp_init(conn);
	CC_start_stmt(conn);
	CC_clear_cursors(conn, TRUE);
	if (0 != (opt & CONN_DEAD))
	{
		conn->status = CONN_DOWN;
		if (conn->pqconn)
		{
			/*
			 * Cleared before it is finished, under CONNLOCK, which
			 * CC_send_cancel_request() holds while it reads pqconn.
			 */
			PGconn	   *pqconn = conn->pqconn;

			conn->pqconn = NULL;
			CONNLOCK_RELEASE(conn);
			QLOG(0, "PQfinish: %p\n", pqconn);
			PQfinish(pqconn);
			CONNLOCK_ACQUIRE(conn);
		}
	}
	else if (set_no_trans)
	{
		CONNLOCK_RELEASE(conn);
		CC_discard_marked_objects(conn);
		CONNLOCK_ACQUIRE(conn);
	}
	if (conn->result_uncommitted)
	{
		CONNLOCK_RELEASE(conn);
		ProcessRollback(conn, TRUE, FALSE);
		CONNLOCK_ACQUIRE(conn);
		conn->result_uncommitted = 0;
	}
	CONNLOCK_RELEASE(conn);
}

void	CC_on_abort_partial(ConnectionClass *conn)
{
MYLOG(0, "entering\n");
	CONNLOCK_ACQUIRE(conn);
	/*
	 * ROLLBACK TO SAVEPOINT undoes SET statement_timeout when the SET
	 * came after the savepoint. We don't know, so have
	 * SC_apply_query_timeout() issue it again.
	 */
	if (conn->stmt_timeout_set_in_trans)
		conn->stmt_timeout_in_effect = STMT_TIMEOUT_UNKNOWN;
	ProcessRollback(conn, TRUE, TRUE);
	CC_discard_marked_objects(conn);
	CONNLOCK_RELEASE(conn);
}

static BOOL
CC_from_PGresult(QResultClass *res, StatementClass *stmt,
				 ConnectionClass *conn, const char *cursor, PGresult **pgres)
{
	BOOL	success = TRUE;

	if (!QR_from_PGresult(res, stmt, conn, cursor, pgres))
	{
		QLOG(0, "\tGetting result from PGresult failed\n");
		success = FALSE;
		/* conn is NULL when QR_next_tuple() fetches the next block */
		if (NULL != conn && 0 >= CC_get_errornumber(conn))
		{
			switch (QR_get_rstatus(res))
			{
				case PORES_NO_MEMORY_ERROR:
					CC_set_error(conn, CONN_NO_MEMORY_ERROR, NULL, __FUNCTION__);
					break;
				case PORES_BAD_RESPONSE:
					CC_set_error(conn, CONNECTION_COMMUNICATION_ERROR, "communication error occurred", __FUNCTION__);
					break;
				default:
					CC_set_error(conn, CONN_EXEC_ERROR, QR_get_message(res), __FUNCTION__);
					break;
			}
		}
	}
	return success;
}

/**
 * @param[in] *self
 * @param[in] rollback_type 
 * 	PER_STATEMENT_ROLLBACK
 * 		
 * 	PER_QUERY_ROLLBACK
 * 		sends ROLLBACK TO _per_query_svp_; RELEASE _per_query_svp_
 * @param[in] ignore_abort 
 * @return
 * 	1: success
 * 	0: failure
 * 
 */
int
CC_internal_rollback(ConnectionClass *self, int rollback_type, BOOL ignore_abort)
{
	int	ret = 0;
	char		cmd[128];
	PGresult   *pgres = NULL;

	if (!CC_is_in_error_trans(self))
		return 1;
	switch (rollback_type)
	{
		case PER_STATEMENT_ROLLBACK:
			GenerateSvpCommand(self, INTERNAL_ROLLBACK_OPERATION, cmd, sizeof(cmd));
			QLOG(0, "PQexec: %p '%s'\n", self->pqconn, cmd);
			pgres = PQexec(self->pqconn, cmd);
			switch (PQresultStatus(pgres))
			{
				case PGRES_COMMAND_OK:
					QLOG(0, "\tok: - 'C' - %s\n", PQcmdStatus(pgres));
				case PGRES_NONFATAL_ERROR:
					ret = 1;
					if (ignore_abort)
						CC_set_no_error_trans(self);
					LIBPQ_update_transaction_status(self);
					break;
				default:
					handle_pgres_error(self, pgres, __FUNCTION__, NULL, TRUE);
					break;
			}
			break;
		case PER_QUERY_ROLLBACK:
			SPRINTF_FIXED(cmd, "%s TO %s;%s %s"
				, rbkcmd, per_query_svp , rlscmd, per_query_svp);
			QLOG(0, "PQsendQuery: %p '%s'\n", self->pqconn, cmd);
			PQsendQuery(self->pqconn, cmd);
			ret = 0;
			while (self->pqconn && (pgres = PQgetResult(self->pqconn)) != NULL)
			{
				switch (PQresultStatus(pgres))
				{
					case PGRES_COMMAND_OK:
						QLOG(0, "\tok: - 'C' - %s\n", PQcmdTuples(pgres));
						ret = 1;
						break;
					case PGRES_COPY_OUT:
					case PGRES_COPY_IN:
					case PGRES_COPY_BOTH:
						/* libpq would report the COPY forever: end it */
						CC_abort_copy(self);
						break;
					case PGRES_NONFATAL_ERROR:
						ret = 1;
					default:
						handle_pgres_error(self, pgres, __FUNCTION__, NULL, !ret);
				}
				PQclear(pgres);
				pgres = NULL;
			}
			if (!ret)
			{
				if (ignore_abort)
					CC_set_no_error_trans(self);
				else
					MYLOG(0, " return error\n");
			}
			LIBPQ_update_transaction_status(self);
			break;
	}
	if (pgres)
		PQclear(pgres);

	return ret;
}

/*
 * End the COPY the connection is in. A COPY IN is ended with no data, so
 * it completes without rows. A COPY OUT can't be ended from our side: the
 * server is streaming at us, so cancel it and swallow whatever is in
 * flight, which would otherwise be the whole table.
 */
static void
end_one_copy(ConnectionClass *self)
{
	PGcancel	*cancel;
	char		errbuf[256];
	char		*copybuf = NULL;

	if (PQputCopyEnd(self->pqconn, NULL) < 0)
	{
		if (NULL != (cancel = PQgetCancel(self->pqconn)))
		{
			PQcancel(cancel, errbuf, sizeof(errbuf));
			PQfreeCancel(cancel);
		}
		while (PQgetCopyData(self->pqconn, &copybuf, 0) >= 0)
			PQfreemem(copybuf);
	}
}

/*
 * A query string can hold more than one COPY, and after one ends the server
 * starts the next. More COPY responses than this mean a server that never
 * stops sending them; libpq reports a COPY status until it is ended.
 */
#define	MAX_COPY_RESPONSES	1000

/*
 * Get the connection out of the COPY sub-protocol it was just put into, so
 * that it stays usable after we reject the statement.  Without this the
 * connection is stuck: libpq keeps reporting the same COPY status and the
 * server keeps waiting on the stream.
 */
void
CC_abort_copy(ConnectionClass *self)
{
	PGresult	*pgres;
	int			copies = 1;

	if (!self->pqconn)
		return;

	end_one_copy(self);

	/* Consume the results the COPY leaves behind, ending any further COPY */
	while ((pgres = PQgetResult(self->pqconn)) != NULL)
	{
		ExecStatusType	status = PQresultStatus(pgres);

		PQclear(pgres);
		if (PGRES_COPY_IN == status ||
			PGRES_COPY_OUT == status ||
			PGRES_COPY_BOTH == status)
		{
			if (++copies > MAX_COPY_RESPONSES)
			{
				CC_set_error(self, CONNECTION_BACKEND_CRAZY, "Unexpected COPY response while ending a COPY", __FUNCTION__);
				CC_on_abort(self, CONN_DEAD);
				break;
			}
			end_one_copy(self);
		}
	}
}

/*
 *	The "result_in" is only used by QR_next_tuple() to fetch another group of rows into
 *	the same existing QResultClass (this occurs when the tuple cache is depleted and
 *	needs to be re-filled).
 *
 *	The "cursor" is used by SQLExecute to associate a statement handle as the cursor name
 *	(i.e., C3326857) for SQL select statements.  This cursor is then used in future
 *	'declare cursor C3326857 for ...' and 'fetch 100 in C3326857' statements.
 *
 * * If issue_begin, send "BEGIN"
 * * if needed, send "SAVEPOINT ..."
 * * Send "query", read result
 * * Send appendq, read result.
 *
 */
QResultHold
CC_send_query_append(ConnectionClass *self, const char *query, QueryInfo *qi, UDWORD flag, StatementClass *stmt, const char *appendq)
{
	CSTR	func = "CC_send_query";
	QResultHold	rhold = {0};
	QResultClass *cmdres = NULL,
			   *retres = NULL,
			   *res = NULL;
	BOOL	ignore_abort_on_conn = ((flag & IGNORE_ABORT_ON_CONN) != 0),
		create_keyset = ((flag & CREATE_KEYSET) != 0),
		issue_begin = ((flag & GO_INTO_TRANSACTION) != 0 && !CC_is_in_trans(self)),
		rollback_on_error, query_rollback, end_with_commit,
		read_only,
		ignore_roundtrip_time = ((self->connInfo.extra_opts & BIT_IGNORE_ROUND_TRIP_TIME) != 0);

	char		*ptr;
	BOOL		ReadyToReturn = FALSE,
				query_completed = FALSE,
				aborted = FALSE,
				used_passed_result_object = FALSE,
			discard_next_begin = FALSE,
			discard_next_savepoint = FALSE,
			discard_next_release = FALSE,
			consider_rollback;
	BOOL	discardTheRest = FALSE;
	int		func_cs_count = 0;
	PQExpBufferData		query_buf = {0};
	size_t		query_len;

	/* QR_set_command() dups this string so doesn't need static */
	char	   *cmdbuffer;
	PGresult   *pgres = NULL;
	notice_receiver_arg nrarg;

	if (appendq)
	{
		MYLOG(0, "conn=%p, query='%s'+'%s'\n", self, query, appendq);
	}
	else
	{
		MYLOG(0, "conn=%p, query='%s'\n", self, query);
	}

	if (!self->pqconn)
	{
		PQExpBufferData	pbuf = {0};
		initPQExpBuffer(&pbuf);
		appendPQExpBuffer(&pbuf, "The connection is down\nFailed to send '%s'", query);
		CC_set_error(self, CONNECTION_COULD_NOT_SEND, pbuf.data, func);
		termPQExpBuffer(&pbuf);
		return rhold;
	}

	ENTER_INNER_CONN_CS(self, func_cs_count);
/* Indicate that we are sending a query to the backend */
	if ((NULL == query) || (query[0] == '\0'))
	{
		CLEANUP_FUNC_CONN_CS(func_cs_count, self);
		return rhold;
	}

	/*
	 * A query sent for a statement runs under that statement's
	 * SQL_ATTR_QUERY_TIMEOUT. The later FETCHes of a cursor, a positioned
	 * DELETE and the reload of a row come here without SC_execute().
	 */
	if (stmt)
		SC_apply_query_timeout(stmt);

	/*
	 *	In case the round trip time can be ignored, the query
	 *	and the appended query would be issued separately.
	 *	Otherwise a multiple command query would be issued.
	 */
	if (appendq && ignore_roundtrip_time)
	{
		QResultHold rholda;

		rhold = CC_send_query_append(self, query, qi, flag, stmt, NULL);
		if (QR_command_maybe_successful(rhold.first))
		{
			rholda = CC_send_query_append(self, appendq, qi, flag & (~(GO_INTO_TRANSACTION)), stmt, NULL);
			if (QR_command_maybe_successful(rholda.first))
				QR_concat(rhold.last, rholda.first);
			else
			{
				QR_Destructor(rhold.first);
				rhold = rholda;
			}
		}
		CLEANUP_FUNC_CONN_CS(func_cs_count, self);
		return rhold;
	}

	rollback_on_error = (flag & ROLLBACK_ON_ERROR) != 0;
	end_with_commit = (flag & END_WITH_COMMIT) != 0;
	read_only = (flag & READ_ONLY_QUERY) != 0;
#define	return DONT_CALL_RETURN_FROM_HERE???
	consider_rollback = (issue_begin || (CC_is_in_trans(self) && !CC_is_in_error_trans(self)) || strnicmp(query, "begin", 5) == 0);
	if (rollback_on_error)
		rollback_on_error = consider_rollback;
	/*
	 * rollback-on-error level 0 (Protocol=7.4-0) means the user has asked
	 * for no automatic savepoint handling -- typically because the server
	 * has no SAVEPOINT support (e.g. QuestDB, Materialize).  In that case we
	 * must not wrap internal queries such as the DEALLOCATE issued when a
	 * prepared statement is freed in "SAVEPOINT _per_query_svp_; ...;
	 * RELEASE _per_query_svp_", or the SAVEPOINT is rejected and aborts the
	 * whole transaction. (issue #208)
	 */
	query_rollback = (rollback_on_error && !end_with_commit && PG_VERSION_GE(self, 8.0)
					  && self->connInfo.rollback_on_error != 0);
	if (!query_rollback && consider_rollback && !end_with_commit)
	{
		/*
		 * The row reloads of ProcessRollback() run for statements that are
		 * not in an API call. Such a statement must not take the rollback
		 * point: SetStatementSvp() locks the connection for it, and only
		 * the end of a call on that statement releases the lock.
		 */
		if (stmt && !self->rollback_in_progress)
		{
			StatementClass	*astmt = SC_get_ancestor(stmt);
			unsigned int svpopt = 0;

			if (read_only)
				svpopt |= SVPOPT_RDONLY;
			if (!ignore_roundtrip_time)
				svpopt |= SVPOPT_REDUCE_ROUNDTRIP;
			if (!CC_started_rbpoint(self))
			{
				if (SQL_ERROR == SetStatementSvp(astmt, svpopt))
				{
					SC_set_error(stmt, STMT_INTERNAL_ERROR, "internal savepoint error", func);
					goto cleanup;
				}
			}
			else
			{
				/*
				 * The rollback point of this call is already set, but
				 * still record what kind of query follows it. A call
				 * that reads first and writes afterwards (e.g. a
				 * positioned DELETE/UPDATE on a partitioned table looks
				 * up the child table's name before writing) must not be
				 * remembered as read-only, or the next call skips its
				 * SAVEPOINT and a failure there rolls the write back.
				 */
				self->opt_in_progress &= svpopt;
			}
		}
	}

	/* append all these together, to avoid round-trips */
	query_len = strlen(query);
	MYLOG(0, "query_len=" FORMAT_SIZE_T "\n", query_len);

	initPQExpBuffer(&query_buf);
	/* issue_begin and query_rollback are exclusive */
	if (issue_begin)
	{
		appendPQExpBuffer(&query_buf, "%s;", bgncmd);
		discard_next_begin = TRUE;
	}
	else if (query_rollback)
	{
		appendPQExpBuffer(&query_buf, "%s %s;", svpcmd, per_query_svp);
		discard_next_savepoint = TRUE;
	}
	appendPQExpBufferStr(&query_buf, query);
	/*
	 * The line feed in front of each ';' keeps a trailing -- comment in
	 * the query from swallowing the commands appended here.
	 */
	if (appendq)
	{
		appendPQExpBuffer(&query_buf, "\n;%s", appendq);
	}
	if (query_rollback)
	{
		appendPQExpBuffer(&query_buf, "\n;%s %s", rlscmd, per_query_svp);
	}
	if (PQExpBufferDataBroken(query_buf))
	{
		CC_set_error(self, CONN_NO_MEMORY_ERROR, "Couldn't alloc buffer for query.", "");
		goto cleanup;
	}

	/* Set up notice receiver */
	nrarg.conn = self;
	nrarg.comment = func;
	nrarg.res = NULL;
	nrarg.stmt = stmt;
	PQsetNoticeReceiver(self->pqconn, receive_libpq_notice, &nrarg);

	QLOG(0, "PQsendQuery: %p '%s'\n", self->pqconn, query_buf.data);
	if (!PQsendQuery(self->pqconn, query_buf.data))
	{
		char *errmsg = PQerrorMessage(self->pqconn);
		QLOG(0, "\nCommunication Error: %s\n", SAFE_STR(errmsg));
		CC_set_error(self, CONNECTION_COMMUNICATION_ERROR, errmsg, func);
		if (PQstatus(self->pqconn) == CONNECTION_BAD)
			CC_on_abort(self, CONN_DEAD); /* give up the connection */
		goto cleanup;
	}
	PQsetSingleRowMode(self->pqconn);

	cmdres = qi ? qi->result_in : NULL;
	if (cmdres)
		used_passed_result_object = TRUE;
	else
	{
		cmdres = QR_Constructor();
		if (!cmdres)
		{
			CC_set_error(self, CONNECTION_COULD_NOT_RECEIVE, "Could not create result info in send_query.", func);
			goto cleanup;
		}
	}
	res = cmdres;
	if (qi)
	{
		res->cmd_fetch_size = qi->fetch_size;
		res->cache_size = qi->row_size;
	}
	nrarg.res = res;

	while (self->pqconn && (pgres = PQgetResult(self->pqconn)) != NULL)
	{
		int status = PQresultStatus(pgres);

		if (discardTheRest)
		{
			/*
			 * libpq reports a COPY status again and again until the
			 * COPY is ended, so end it here or we'd never reach the
			 * end of the reply.
			 */
			if (PGRES_COPY_IN == status ||
				PGRES_COPY_OUT == status ||
				PGRES_COPY_BOTH == status)
				CC_abort_copy(self);
			PQclear(pgres);
			pgres = NULL;
			continue;
		}
		switch (status)
		{
			case PGRES_COMMAND_OK:
				/* portal query command, no tuples returned */
				/* read in the return message from the backend */
				cmdbuffer = PQcmdStatus(pgres);
				QLOG(0, "\tok: - 'C' - %s\n", cmdbuffer);

				if (query_completed)	/* allow for "show" style notices */
				{
					if (used_passed_result_object)
					{
						/*
						 * The reply to a FETCH carries exactly one
						 * result. Never chain anything behind the
						 * caller's object: the aborted clean-up below
						 * would destroy it.
						 */
						CC_set_error(self, CONNECTION_BACKEND_CRAZY, "Unexpected extra result (send_query)", func);
						QR_set_rstatus(res, PORES_FATAL_ERROR);
						QR_set_aborted(res, TRUE);
						aborted = TRUE;
						discardTheRest = TRUE;
						break;
					}
					QR_concat(res, QR_Constructor());
					if (!QR_nextr(res))
					{
						CC_set_error(self, CONNECTION_COULD_NOT_RECEIVE, "Could not create result info in send_query.", func);
						ReadyToReturn = TRUE;
						retres = NULL;
						break;
					}
					res = QR_nextr(res);
					nrarg.res = res;
				}

				MYLOG(0, " setting cmdbuffer = '%s'\n", cmdbuffer);

				my_trim(cmdbuffer); /* get rid of trailing space */
				if (strnicmp(cmdbuffer, bgncmd, strlen(bgncmd)) == 0)
				{
					CC_set_in_trans(self);
					if (discard_next_begin) /* discard the automatically issued BEGIN */
					{
						discard_next_begin = FALSE;
						break; /* discard the result */
					}
				}
				/*
				 * There are 2 risks to RELEASE an internal savepoint.
				 * One is to RELEASE the savepoint invalidated
				 * due to manually issued ROLLBACK or RELEASE.
				 * Another is to invalidate manual SAVEPOINTs unexpectedly
				 * by RELEASing the internal savepoint.
				 */
				else if (strnicmp(cmdbuffer, svpcmd, strlen(svpcmd)) == 0)
				{
					if (discard_next_savepoint)
					{
						discard_next_savepoint = FALSE;
						discard_next_release = TRUE;
MYLOG(DETAIL_LOG_LEVEL, "Discarded a SAVEPOINT result\n");
						break; /* discard the result */
					}
					if (SAVEPOINT_IN_PROGRESS == self->internal_op)
					{
						CC_start_rbpoint(self);
						self->internal_op = 0;
						break; /* discard the result */
					}
					/* Don't release the internal savepoint */
					self->internal_svp = 0;
				}
				else if (strnicmp(cmdbuffer, rbkcmd, strlen(rbkcmd)) == 0)
				{
					CC_mark_cursors_doubtful(self);
					CC_set_in_error_trans(self); /* mark the transaction error in case of manual rollback */
					self->internal_svp = 0; /* possibly an internal savepoint is invalid */
					self->opt_previous = 0; /* unknown */
					CC_init_opt_in_progress(self);
				}
				else if (strnicmp(cmdbuffer, rlscmd, strlen(rlscmd)) == 0)
				{
					if (discard_next_release)
					{
MYLOG(DETAIL_LOG_LEVEL, "Discarded a RELEASE result\n");
						discard_next_release = FALSE;
						break; /* discard the result */
					}
					self->internal_svp = 0;
					if (SAVEPOINT_IN_PROGRESS == self->internal_op)
						break; /* discard the result */
				}
				/*
				 *	DROP TABLE or ALTER TABLE may change
				 *	the table definition. So clear the
				 *	col_info cache though it may be too simple.
				 */
				else if (strnicmp(cmdbuffer, "DROP TABLE", 10) == 0 ||
						 strnicmp(cmdbuffer, "ALTER TABLE", 11) == 0)
					CC_clear_col_info(self, FALSE);
				else
				{
					ptr = strrchr(cmdbuffer, ' ');
					if (ptr)
						res->recent_processed_row_count = pg_atoi(ptr + 1);
					else
						res->recent_processed_row_count = -1;
				}

				if (QR_command_successful(res))
					QR_set_rstatus(res, PORES_COMMAND_OK);
				QR_set_command(res, cmdbuffer);
				query_completed = TRUE;
				MYLOG(0, " returning res = %p\n", res);
				break;

			case PGRES_EMPTY_QUERY:
				/* We return the empty query */
				QR_set_rstatus(res, PORES_EMPTY_QUERY);
				break;
			case PGRES_NONFATAL_ERROR:
				handle_pgres_error(self, pgres, "send_query", res, FALSE);
				if (stmt)
					stmt->has_notice = 1;
				break;

			case PGRES_BAD_RESPONSE:
			case PGRES_FATAL_ERROR:
				handle_pgres_error(self, pgres, "send_query", res, TRUE);

				/* We should report that an error occurred. Zoltan */
				aborted = TRUE;

				query_completed = TRUE;
				break;
			case PGRES_TUPLES_OK:
				QLOG(0, "\tok: - 'T' - %s\n", PQcmdStatus(pgres));
			case PGRES_SINGLE_TUPLE:
				if (query_completed)
				{
					if (used_passed_result_object)
					{
						/* see PGRES_COMMAND_OK above */
						CC_set_error(self, CONNECTION_BACKEND_CRAZY, "Unexpected extra result (send_query)", func);
						QR_set_rstatus(res, PORES_FATAL_ERROR);
						QR_set_aborted(res, TRUE);
						aborted = TRUE;
						discardTheRest = TRUE;
						break;
					}
					QR_concat(res, QR_Constructor());
					if (!QR_nextr(res))
					{
						CC_set_error(self, CONNECTION_COULD_NOT_RECEIVE, "Could not create result info in send_query.", func);
						ReadyToReturn = TRUE;
						retres = NULL;
						break;
					}
					if (create_keyset)
					{
						QR_set_haskeyset(QR_nextr(res));
						if (stmt)
						{
							if (stmt->num_key_fields < 0) /* for safety */
								CheckPgClassInfo(stmt);
							QR_nextr(res)->num_key_fields = stmt->num_key_fields;
						}
					}
					MYLOG(0, " 'T' no result_in: res = %p\n", QR_nextr(res));
					res = QR_nextr(res);
					nrarg.res = res;

					if (qi)
					{
						QR_set_cache_size(res, qi->row_size);
						res->cmd_fetch_size = qi->fetch_size;
					}
				}
				if (!used_passed_result_object)
				{
					const char *cursor = qi ? qi->cursor : NULL;
					if (create_keyset)
					{
						QR_set_haskeyset(res);
						if (stmt)
						{
							if (stmt->num_key_fields < 0) /* for safety */
								CheckPgClassInfo(stmt);
							res->num_key_fields = stmt->num_key_fields;
						}
						if (cursor && cursor[0])
							QR_set_synchronize_keys(res);
					}
					if (CC_from_PGresult(res, stmt, self, cursor, &pgres))
						query_completed = TRUE;
					else
					{
						aborted = TRUE;
						/*
						 * In single-row mode the rest of the rows and the
						 * final PGRES_TUPLES_OK would be read into res again,
						 * replacing the error with a successful result.
						 */
						discardTheRest = TRUE;
						if (QR_command_maybe_successful(res))
							retres = NULL;
						else
							retres = cmdres;
					}
				}
				else
				{				/* next fetch, so reuse an existing result */
					const char *cursor = res->cursor_name;

					/*
					 * called from QR_next_tuple and must return
					 * immediately.
					 */
					if (!CC_from_PGresult(res, stmt, NULL, cursor, &pgres))
					{
						retres = NULL;
						discardTheRest = TRUE;
						break;
					}
					/*
					 * Without this, the checks for an unexpected extra
					 * result after the FETCH reply never run, and a second
					 * row set is appended to the caller's cache.
					 */
					query_completed = TRUE;
					retres = cmdres;
				}
				if (res->rstatus == PORES_TUPLES_OK && res->notice)
				{
					QR_set_rstatus(res, PORES_NONFATAL_ERROR);
				}
				else if (PORES_NO_MEMORY_ERROR == QR_get_rstatus(res))
				{
					PGcancel *cancel;
					char	dummy[8];

					discardTheRest = TRUE;
					if (NULL != (cancel = PQgetCancel(self->pqconn)))
					{
						PQcancel(cancel, dummy, sizeof(dummy));
						PQfreeCancel(cancel);
					}
					else
						goto cleanup;
				}
				break;
			case PGRES_COPY_OUT:
			case PGRES_COPY_IN:
			case PGRES_COPY_BOTH:
				CC_abort_copy(self);
				CC_set_error(self, CONN_NOT_IMPLEMENTED_ERROR, "COPY ... FROM STDIN / TO STDOUT is not supported in ODBC", func);
				QR_set_rstatus(res, PORES_FATAL_ERROR);

				/* see CC_log_error() about the lock */
				CONNLOCK_ACQUIRE(self);
				MYLOG(0, " error - %s\n", CC_get_errormsg(self));
				CONNLOCK_RELEASE(self);
				ReadyToReturn = TRUE;
				retres = NULL;
				goto cleanup;
			default:
				/* skip the unexpected response if possible */
				CC_set_error(self, CONNECTION_BACKEND_CRAZY, "Unexpected result status (send_query)", func);
				handle_pgres_error(self, pgres, "send_query", res, TRUE);
				CC_on_abort(self, CONN_DEAD);

				/* see CC_log_error() about the lock */
				CONNLOCK_ACQUIRE(self);
				MYLOG(0, " error - %s\n", CC_get_errormsg(self));
				CONNLOCK_RELEASE(self);
				ReadyToReturn = TRUE;
				retres = NULL;
				break;
		}

		if (pgres)
		{
			PQclear(pgres);
			pgres = NULL;
		}
	}

cleanup:
	if (self->pqconn)
		PQsetNoticeReceiver(self->pqconn, receive_libpq_notice, NULL);
	if (pgres != NULL)
	{
		PQclear(pgres);
		pgres = NULL;
	}
MYLOG(DETAIL_LOG_LEVEL, " rollback_on_error=%d CC_is_in_trans=%d discard_next_savepoint=%d query_rollback=%d\n", rollback_on_error, CC_is_in_trans(self), discard_next_savepoint, query_rollback);
	if (rollback_on_error && CC_is_in_trans(self) && !discard_next_savepoint)
	{
		if (query_rollback)
		{
			if (!CC_internal_rollback(self, PER_QUERY_ROLLBACK, ignore_abort_on_conn))
				ignore_abort_on_conn = FALSE;
		}
		else if (CC_is_in_error_trans(self))
		{
			QLOG(0, "PQexec: %p '%s'\n", self->pqconn, rbkcmd);
			pgres = PQexec(self->pqconn, rbkcmd);
		}
		/*
		 * XXX: we don't check the result here. Should we? We're rolling back,
		 * so it's not clear what else we can do on error. Giving an error
		 * message to the application would be nice though.
		 */
		if (pgres != NULL)
		{
			PQclear(pgres);
			pgres = NULL;
		}
	}

#undef	return
	/*
	 * Break before being ready to return.
	 */
	if (!ReadyToReturn)
		retres = cmdres;

	if (!PQExpBufferDataBroken(query_buf))
		termPQExpBuffer(&query_buf);

	/*
	 * Cleanup garbage results before returning.
	 */
	if (cmdres && retres != cmdres && !used_passed_result_object)
		QR_Destructor(cmdres);
	/*
	 * Cleanup the aborted result if specified
	 */
	if (retres)
	{
		if (aborted)
		{
			/** if (ignore_abort_on_conn)
			{
				if (!used_passed_result_object)
				{
					QR_Destructor(retres);
					retres = NULL;
				}
			} **/
			if (retres)
			{
				/*
				 *	discard results other than errors.
				 */
				QResultClass	*qres;
				for (qres = retres; QR_nextr(qres); qres = retres)
				{
					if (QR_get_aborted(qres))
						break;
					/*
					 * The caller owns the object it passed in, and may
					 * already have chained results behind it (refcursors).
					 * Never destroy it here.
					 */
					if (used_passed_result_object && qres == cmdres)
						break;
					retres = QR_nextr(qres);
					QR_detach(qres);
					QR_Destructor(qres);
				}
				/*
				 *	If error message isn't set
				 */
				if (ignore_abort_on_conn)
				{
					CC_set_errornumber(self, CONN_ERROR_IGNORED);
					if (retres)
						QR_set_rstatus(retres, PORES_NONFATAL_ERROR);
MYLOG(DETAIL_LOG_LEVEL, " ignored abort_on_conn\n");
				}
				else if (retres)
				{
					/* see CC_log_error() about the lock */
					CONNLOCK_ACQUIRE(self);
					if (NULL == CC_get_errormsg(self) ||
					    !CC_get_errormsg(self)[0])
						CC_set_errormsg(self, QR_get_message(retres));
					if (!self->sqlstate[0])
						STRCPY_FIXED(self->sqlstate, retres->sqlstate);
					CONNLOCK_RELEASE(self);
				}
			}
		}
	}

	/*
	 * Update our copy of the transaction status.
	 *
	 * XXX: Once we stop using the socket directly, and do everything with
	 * libpq, we can get rid of the transaction_status field altogether
	 * and always ask libpq for it.
	 *
	 * When a transaction has ended, LIBPQ_update_transaction_status()
	 * calls CC_on_commit() or CC_on_abort(). They go through the results
	 * of every statement of the connection, so the connection's cs is
	 * held until that is done. If cs were released first, another thread
	 * could take it after this call has sent COMMIT and find
	 * CC_is_in_trans() true. That thread would not send BEGIN. The
	 * thread would then open a large object descriptor, and the server
	 * would close it as soon as lo_open() returns.
	 */
	LIBPQ_update_transaction_status(self);
	CLEANUP_FUNC_CONN_CS(func_cs_count, self);

	if (retres)
		QR_set_conn(retres, self);
	rhold.first = retres;
	/*
	 *	"last" is only meaningful as the tail of the chain that starts
	 *	at "first". Without a first result the chain res belongs to was
	 *	destroyed above (or belongs to the caller), so don't hand out
	 *	a pointer into it.
	 */
	rhold.last = retres ? res : NULL;
	return rhold;
}

#define MAX_SEND_FUNC_ARGS	3
static const char *func_param_str[MAX_SEND_FUNC_ARGS + 1] =
{
	"()",
	"($1)",
	"($1, $2)",
	"($1, $2, $3)"
};

static
Int8 odbc_hton64(Int8 h64)
{
	union {
		Int8	n64;
		UInt4	i32[2];
	} u;

	u.i32[0] = htonl((UInt4) (h64 >> 32));
	u.i32[1] = htonl((UInt4) h64);

	return u.n64;
}

static
Int8 odbc_ntoh64(Int8 n64)
{
	union {
		Int8	h64;
		UInt4	i32[2];
	} u;
	Int8 result;

	u.h64 = n64;
	result = ntohl(u.i32[0]);
	result <<= 32;
	result |= ntohl(u.i32[1]);

	return result;
}


int
CC_send_function(ConnectionClass *self, const char *fn_name, void *result_buf, Int4 result_buf_len, int *actual_result_len, int result_is_int, LO_ARG *args, int nargs)
{
	int			i;
	int			ret = FALSE;
	int			func_cs_count = 0;
	char		sqlbuffer[1000];
	PGresult   *pgres = NULL;
	Oid			paramTypes[MAX_SEND_FUNC_ARGS];
	char	   *paramValues[MAX_SEND_FUNC_ARGS];
	int			paramLengths[MAX_SEND_FUNC_ARGS];
	int			paramFormats[MAX_SEND_FUNC_ARGS];
	Int4		intParamBufs[MAX_SEND_FUNC_ARGS];
	Int8		int8ParamBufs[MAX_SEND_FUNC_ARGS];

	MYLOG(0, "conn=%p, fn_name=%s, result_is_int=%d, nargs=%d\n", self, fn_name, result_is_int, nargs);

	/* Finish the pending extended query first */
#define	return DONT_CALL_RETURN_FROM_HERE???
	ENTER_INNER_CONN_CS(self, func_cs_count);

	SPRINTF_FIXED(sqlbuffer, "SELECT pg_catalog.%s%s", fn_name,
			 func_param_str[nargs]);
	for (i = 0; i < nargs; ++i)
	{
		MYLOG(0, "  arg[%d]: len = %d, isint = %d, integer = " FORMATI64 ", ptr = %p\n", i, args[i].len, args[i].isint, args[i].isint == 2 ? args[i].u.integer64 : args[i].u.integer, args[i].u.ptr);
		/* integers are sent as binary, others as text */
		if (args[i].isint == 2)
		{
			paramTypes[i] = PG_TYPE_INT8;
			int8ParamBufs[i] = odbc_hton64(args[i].u.integer64);
			paramValues[i] = (char *) &int8ParamBufs[i];
			paramLengths[i] = 8;
			paramFormats[i] = 1;
		}
		else if (args[i].isint)
		{
			paramTypes[i] = PG_TYPE_INT4;
			intParamBufs[i] = htonl(args[i].u.integer);
			paramValues[i] = (char *) &intParamBufs[i];
			paramLengths[i] = 4;
			paramFormats[i] = 1;
		}
		else
		{
			paramTypes[i] = 0;
			paramValues[i] = args[i].u.ptr;
			paramLengths[i] = args[i].len;
			paramFormats[i] = 1;
		}
	}

	QLOG(0, "PQexecParams: %p '%s' nargs=%d\n", self->pqconn, sqlbuffer, nargs);
	pgres = PQexecParams(self->pqconn, sqlbuffer, nargs,
						 paramTypes, (const char * const *) paramValues,
						 paramLengths, paramFormats, 1);

	MYLOG(0, "done sending function\n");

	if (PQresultStatus(pgres) == PGRES_TUPLES_OK)
		QLOG(0, "\tok: - 'T' - %s\n", PQcmdStatus(pgres));
	else
	{
		handle_pgres_error(self, pgres, "send_query", NULL, TRUE);
		goto cleanup;
	}

	if (PQnfields(pgres) != 1 || PQntuples(pgres) != 1)
	{
		CC_set_errormsg(self, "unexpected result set from large_object function");
		goto cleanup;
	}

	*actual_result_len = PQgetlength(pgres, 0, 0);

	QLOG(0, "\tgot result with length: %d\n", *actual_result_len);

	/*
	 * An integer result must be present. PQgetlength() is 0 for a NULL
	 * or empty reply, which would otherwise skip the copy below and leave
	 * the caller's result_buf unset while reporting success.
	 */
	if (result_is_int && *actual_result_len <= 0)
	{
		CC_set_errormsg(self, "null result from large_object function");
		goto cleanup;
	}

	if (*actual_result_len > 0)
	{
		char *value = PQgetvalue(pgres, 0, 0);
		if (result_is_int == 2)
		{
			Int8 int8val;
			/*
			 * The reply length is server-controlled; never read more
			 * than the server sent, and never write past result_buf.
			 */
			if (*actual_result_len < (int) sizeof(Int8))
			{
				CC_set_errormsg(self, "short int8 result from large_object function");
				goto cleanup;
			}
			memcpy(&int8val, value, sizeof(Int8));
			int8val = odbc_ntoh64(int8val);
			memcpy(result_buf, &int8val, sizeof(Int8));
MYLOG(0, "int8 result=" FORMATI64 "\n", int8val);
		}
		else if (result_is_int)
		{
			Int4 int4val;
			if (*actual_result_len < (int) sizeof(Int4))
			{
				CC_set_errormsg(self, "short int4 result from large_object function");
				goto cleanup;
			}
			memcpy(&int4val, value, sizeof(Int4));
			int4val = ntohl(int4val);
			memcpy(result_buf, &int4val, sizeof(Int4));
		}
		else
		{
			/*
			 * Clamp the copy to the caller's buffer. The server
			 * controls *actual_result_len, so without this a large
			 * reply overflows result_buf. The clamped length is what
			 * the caller sees, so a short read is reported as usual.
			 */
			if (*actual_result_len > result_buf_len)
				*actual_result_len = result_buf_len;
			if (*actual_result_len > 0)
				memcpy(result_buf, value, *actual_result_len);
		}
	}

	ret = TRUE;

cleanup:
#undef	return
	CLEANUP_FUNC_CONN_CS(func_cs_count, self);
	if (pgres)
		PQclear(pgres);
	return ret;
}


char
CC_send_settings(ConnectionClass *self, const char *set_query)
{
	HSTMT		hstmt;
	RETCODE		result;
	char		status = TRUE;
	char	   *cs,
			   *ptr;
	ssize_t		next_cmd;
	CSTR func = "CC_send_settings";


	MYLOG(0, "entering...\n");

	if (set_query == NULL) return TRUE;

/*
 *	This function must use the local odbc API functions since the odbc state
 *	has not transitioned to "connected" yet.
 */

	result = PGAPI_AllocStmt(self, &hstmt, 0);
	if (!SQL_SUCCEEDED(result))
		return FALSE;

	/* non-external handle ensures no BEGIN/COMMIT/ABORT stuff */

	cs = strdup(set_query);
	if (cs == NULL)
	{
		CC_set_error(self, CONN_NO_MEMORY_ERROR, "Couldn't alloc buffer for query.", func);
		return FALSE;
	}

	/*
	 * Execute the commands one at a time. Let the query scanner find the
	 * end of each command so that a semicolon inside a literal, a quoted
	 * identifier, a dollar quote or a comment does not end the command.
	 */
	ptr = cs;
	while (ptr)
	{
		char	*next = NULL;

		SC_scanQueryAndCountParams(ptr, self, &next_cmd, NULL, NULL, NULL);
		if (next_cmd >= 0)
		{
			ptr[next_cmd] = '\0';
			next = ptr + next_cmd + 1;
		}
		if ('\0' != ptr[strspn(ptr, " \t\r\n")]) /* skip empty commands */
		{
			result = PGAPI_ExecDirect(hstmt, (SQLCHAR *) ptr, SQL_NTS, 0);
			if (!SQL_SUCCEEDED(result))
				status = FALSE;

			MYLOG(0, "result %d, status %d from '%s'\n", result, status, ptr);
		}
		ptr = next;
	}
	free(cs);

	PGAPI_FreeStmt(hstmt, SQL_DROP);

	return status;
}


/*
 *	This function is just a hack to get the oid of our Large Object oid type.
 *	If a real Large Object oid type is made part of Postgres, this function
 *	will go away and the define 'PG_TYPE_LO' will be updated.
 */
static SQLRETURN
CC_lookup_lo(ConnectionClass *self)
{
	SQLRETURN	ret = SQL_SUCCESS;
	QResultClass	*res;

	MYLOG(0, "entering...\n");

	/*
	 * pg_type can hold a type named lo in every schema. Another user can
	 * create one in a schema that the user owns, and any user can create
	 * one in the temporary schema of a session. A type in the temporary
	 * schema of another session is never taken. Take the type that this
	 * session sees under the name lo. The ::lo cast of a large object
	 * parameter names the same type. Without a visible type, take the
	 * type of the lo extension, which can be in a schema outside the
	 * search_path. Take it only if a superuser or the database owner owns
	 * the extension. From PostgreSQL 13 on, lo is a trusted extension:
	 * any user with CREATE on the database can create it in a schema that
	 * the user owns, and then owns the extension. The server has
	 * extensions from 9.1 on.
	 */
	if (PG_VERSION_GE(self, 9.1))
		res = CC_send_query(self,
			"select t.oid, t.typbasetype from pg_catalog.pg_type t"
			" where t.typname operator(pg_catalog.=) '" PG_TYPE_LO_NAME "'"
			" and not pg_catalog.pg_is_other_temp_schema(t.typnamespace)"
			" and (pg_catalog.pg_type_is_visible(t.oid) or exists"
			" (select 1 from pg_catalog.pg_depend d, pg_catalog.pg_extension e"
			" where d.classid operator(pg_catalog.=)"
			" 'pg_catalog.pg_type'::pg_catalog.regclass"
			" and d.objid operator(pg_catalog.=) t.oid"
			" and d.refclassid operator(pg_catalog.=)"
			" 'pg_catalog.pg_extension'::pg_catalog.regclass"
			" and d.refobjid operator(pg_catalog.=) e.oid"
			" and d.deptype operator(pg_catalog.=) 'e'"
			" and e.extname operator(pg_catalog.=) '" PG_TYPE_LO_NAME "'"
			" and (e.extowner operator(pg_catalog.=)"
			" (select db.datdba from pg_catalog.pg_database db"
			" where db.datname operator(pg_catalog.=)"
			" pg_catalog.current_database())"
			" or exists (select 1 from pg_catalog.pg_roles r"
			" where r.oid operator(pg_catalog.=) e.extowner"
			" and r.rolsuper))))"
			" order by pg_catalog.pg_type_is_visible(t.oid) desc",
			NULL, READ_ONLY_QUERY, NULL);
	else
		res = CC_send_query(self,
			"select oid, typbasetype from pg_catalog.pg_type"
			" where typname operator(pg_catalog.=) '" PG_TYPE_LO_NAME "'"
			" and pg_catalog.pg_type_is_visible(oid)",
			NULL, READ_ONLY_QUERY, NULL);

	if (!QR_command_maybe_successful(res))
		ret = SQL_ERROR;
	else if (QR_NumResultCols(res) >= 2 &&
		 QR_get_num_cached_tuples(res) > 0 &&
		 NULL != QR_get_value_backend_text(res, 0, 0) &&
		 NULL != QR_get_value_backend_text(res, 0, 1))
	{
		OID	basetype;

		self->lobj_type = QR_get_value_backend_int(res, 0, 0, NULL);
		basetype = QR_get_value_backend_int(res, 0, 1, NULL);
		if (PG_TYPE_OID == basetype)
			self->lo_is_domain = 1;
		else if (0 != basetype)
		{
			/*
			 * A domain over a type other than oid is not a large object
			 * type, so lobj_type must not keep its OID. lobj_type must
			 * not be 0 either: 0 is also the type of a parameter whose
			 * type is not known, and such a parameter would be taken
			 * for a large object.
			 */
			self->lobj_type = PG_TYPE_LO_UNDEFINED;
		}
	}
	QR_Destructor(res);
	MYLOG(0, "Got the large object oid: %d\n", self->lobj_type);
	return ret;
}


/*
 *	This function initializes the version of PostgreSQL from
 *	connInfo.protocol that we're connected to.
 *	h-inoue 01-2-2001
 */
void
CC_initialize_pg_version(ConnectionClass *self)
{
	STRCPY_FIXED(self->pg_version, "7.4");
	self->pg_version_major = 7;
	self->pg_version_minor = 4;
}


void
CC_log_error(const char *func, const char *desc, const ConnectionClass *self)
{
#define NULLCHECK(a) (a ? a : "(NULL)")

	if (self)
	{
		/*
		 * Another thread's call on the connection can replace and free
		 * the message, under the connection's slock, while a call on one
		 * of its statements logs it. CC_set_error() calls this with the
		 * lock held, so the lock must be recursive.
		 */
		CONNLOCK_ACQUIRE((ConnectionClass *) self);
		MYLOG(0, "CONN ERROR: func=%s, desc='%s', errnum=%d, errmsg='%s'\n", func, desc, self->__error_number, NULLCHECK(self->__error_message));
		CONNLOCK_RELEASE((ConnectionClass *) self);
		MYLOG(DETAIL_LOG_LEVEL, "            ------------------------------------------------------------\n");
		MYLOG(DETAIL_LOG_LEVEL, "            henv=%p, conn=%p, status=%u, num_stmts=%d\n", self->henv, self, self->status, self->num_stmts);
		MYLOG(DETAIL_LOG_LEVEL, "            pqconn=%p, stmts=%p, lobj_type=%d\n", self->pqconn, self->stmts, self->lobj_type);
	}
	else
	{
		MYLOG(0, "INVALID CONNECTION HANDLE ERROR: func=%s, desc='%s'\n", func, desc);
	}
}

/*
 *	Ask the server for current_schema(). The answer is not kept for the
 *	next call: SET ROLE, set_config(), RESET, a rollback and the end of a
 *	SET LOCAL all change it, and the driver sees none of them. A name
 *	kept from an earlier call makes the catalog functions describe a
 *	table of the same name in the schema that was current before.
 *
 *	Returns a copy for the caller to free, or NULL when the query fails
 *	or current_schema() is NULL, which it is when search_path names no
 *	existing schema.
 */
char *
CC_get_current_schema(ConnectionClass *conn)
{
	QResultClass	*res;
	char	*current_schema = NULL;

	if (res = CC_send_query(conn, "select pg_catalog.current_schema()",
							NULL, READ_ONLY_QUERY, NULL),
		QR_command_maybe_successful(res))
	{
		/* a reply with rows but no columns has no tuple storage */
		if (QR_get_num_total_tuples(res) == 1 &&
		    QR_NumResultCols(res) >= 1)
		{
			char *curschema = QR_get_value_backend_text(res, 0, 0);
			if (curschema)
				current_schema = strdup(curschema);
		}
	}
	QR_Destructor(res);
	return current_schema;
}

int	CC_mark_a_object_to_discard(ConnectionClass *conn, int type, const char *plan)
{
	int	cnt = conn->num_discardp + 1, plansize;
	char	*pname;

	CC_REALLOC_return_with_error(conn->discardp, char *,
		(cnt * sizeof(char *)), conn, "Couldn't alloc discardp.", -1);
	plansize = strlen(plan) + 2;
	CC_MALLOC_return_with_error(pname, char, plansize,
		conn, "Couldn't alloc discardp mem.", -1);
	pname[0] = (char) type;	/* 's':prepared statement 'p':cursor */
	strncpy_null(pname + 1, plan, plansize - 1);
	conn->discardp[conn->num_discardp++] = pname;

	return 1;
}

int	CC_discard_marked_objects(ConnectionClass *conn)
{
	QResultClass *res;
	char	*pname, *cmd;
	size_t	cmdlen;

	if (conn->num_discardp <= 0)
		return 0;
	while (conn->num_discardp > 0)
	{
		/*
		 * Take the entry off the list before sending its query. The
		 * transaction status of the reply may re-enter this function
		 * via CC_on_commit() or CC_on_abort(), which would otherwise
		 * send and free the same entry again.
		 */
		pname = conn->discardp[--conn->num_discardp];
		/* a refcursor's name comes from the server and has no length limit */
		cmdlen = strlen(pname + 1) + sizeof("DEALLOCATE \"\"");
		cmd = malloc(cmdlen);
		if (cmd)
		{
			if ('s' == pname[0])
				snprintf(cmd, cmdlen, "DEALLOCATE \"%s\"", pname + 1);
			else
				snprintf(cmd, cmdlen, "CLOSE \"%s\"", pname + 1);
		}
		free(pname);
		if (!cmd)
			continue;
		res = CC_send_query(conn, cmd, NULL, ROLLBACK_ON_ERROR | IGNORE_ABORT_ON_CONN | READ_ONLY_QUERY, NULL);
		free(cmd);
		QR_Destructor(res);
	}

	return 1;
}

/*
 * Update the connection after a prepared command of the application
 * succeeded. cmdtag is the command tag the server returned, such as
 * "SAVEPOINT" or "ROLLBACK". CC_send_query_append() does the same for
 * the commands it sends.
 *
 * Two things break if this is not called:
 *
 * - After ROLLBACK TO SAVEPOINT, a keyset-driven cursor keeps the keys
 *   of rows that the rollback undid. A positioned update or delete
 *   then misses its row.
 * - After SAVEPOINT, RELEASE or ROLLBACK, the driver's own savepoint
 *   may be gone or may sit before the application's savepoint. The
 *   driver must not release it.
 */
void
CC_on_command_complete(ConnectionClass *self, const char *cmdtag)
{
	if (strnicmp(cmdtag, svpcmd, strlen(svpcmd)) == 0 ||
		strnicmp(cmdtag, rlscmd, strlen(rlscmd)) == 0)
		self->internal_svp = 0;
	else if (strnicmp(cmdtag, rbkcmd, strlen(rbkcmd)) == 0)
	{
		CC_mark_cursors_doubtful(self);
		/*
		 * With this flag set, LIBPQ_update_transaction_status() calls
		 * CC_on_abort_partial(), which restores the keys of the cursors.
		 */
		CC_set_in_error_trans(self);
		self->internal_svp = 0;
		self->opt_previous = 0;
		CC_init_opt_in_progress(self);
	}
	LIBPQ_update_transaction_status(self);
}

static void
LIBPQ_update_transaction_status(ConnectionClass *self)
{
	if (!self->pqconn)
		return;

	MYLOG(DETAIL_LOG_LEVEL, "transactionStatus=%d\n", PQtransactionStatus(self->pqconn));
	switch (PQtransactionStatus(self->pqconn))
	{
		case PQTRANS_IDLE:	// correspond to 'I' in ReadyForQuery message
			if (CC_is_in_trans(self))
			{
				if (CC_is_in_error_trans(self))
					CC_on_abort(self, NO_TRANS);
				else
					CC_on_commit(self);
			}
			break;

		case PQTRANS_INTRANS:	// correspond to 'T' in ReadyForQuery message
			CC_set_in_trans(self);
			if (CC_is_in_error_trans(self))
			{
				CC_set_no_error_trans(self);
				CC_on_abort_partial(self);
			}
			break;

		case PQTRANS_INERROR:	// correspond to 'E' in ReadyForQuery message
			CC_set_in_trans(self);
			CC_set_in_error_trans(self);
			break;

		case PQTRANS_ACTIVE:	// no correspondence in ReadyForQuery message
			/*
			 * A query is still executing. It's not necessary to consider this status.
			 */
			// CC_set_in_trans(self);
			break;

		default: 			/* unknown status */
			break;
	}
}

/* the most keywords LIBPQ_connect() sets itself, before the pqopt ones */
#define        PROTOCOL3_FIXED_OPTS    16

/*
 * Return TRUE if the value of the libpq keyword is a secret. options is
 * libpq's description of the connection options, or NULL; libpq marks the
 * passwords it knows of with a dispchar of '*'.
 */
static BOOL
conninfo_value_is_secret(const PQconninfoOption *options, const char *keyword)
{
	const PQconninfoOption *option;

	if (is_sensitive_conninfo_param(keyword))
		return TRUE;
	for (option = options; option && option->keyword; option++)
	{
		if (stricmp(option->keyword, keyword) == 0)
			return NULL != option->dispchar && '*' == option->dispchar[0];
	}
	return FALSE;
}

/*
 * Log the options that PQconninfoParse() found in pqopt, with the secret
 * values masked. The options are logged as libpq read them, rather than as
 * the string was written: a value is masked the way libpq parsed it, so
 * quoting and escapes in the string can't end the masking early.
 */
static void
log_pqopt_options(const PQconninfoOption *options)
{
	const PQconninfoOption *option;
	BOOL	first = TRUE;

	MYLOG(0, "pqopt={");
	for (option = options; option && option->keyword; option++)
	{
		if (NULL == option->val)
			continue;
		if (conninfo_value_is_secret(options, option->keyword))
			MYPRINTF(0, "%s%s=" REDACTED_CONNINFO_VALUE, first ? "" : " ",
					 option->keyword);
		else
			MYPRINTF(0, "%s%s='%s'", first ? "" : " ", option->keyword,
					 option->val);
		first = FALSE;
	}
	MYPRINTF(0, "}\n");
}

/*
 * Return TRUE if libpq has a source of its own for sslmode that the driver
 * does not read: a service, named in pqopt or by PGSERVICE, or PGSSLMODE.
 * options is what PQconninfoParse() made of pqopt. PQconninfoParse() does
 * not expand a service. An sslmode in pqopt itself does not make this
 * TRUE. When this returns FALSE, LIBPQ_connect() passes the driver's
 * default and refuses an sslmode in pqopt that differs from it. When this
 * returns TRUE, an sslmode in pqopt goes to libpq without that check, and
 * libpq prefers it to the service and the environment.
 */
static BOOL
sslmode_is_left_to_libpq(const PQconninfoOption *options)
{
	const PQconninfoOption *option;
	const char *env;

	for (option = options; option && option->keyword; option++)
	{
		BOOL	is_service = (strcmp(option->keyword, "service") == 0);

		if (!is_service && strcmp(option->keyword, "sslmode") != 0)
			continue;
		if (is_service && NULL != option->val)
			return TRUE;
		/* PGSERVICE, PGSSLMODE: an empty one does not set a value */
		if (NULL != option->envvar &&
		    NULL != (env = getenv(option->envvar)) && env[0] != '\0')
			return TRUE;
	}
	return FALSE;
}

/*
 * Copy libpq's message for a pqopt that it could not parse to buf, with
 * the text libpq quotes from pqopt replaced by REDACTED_CONNINFO_VALUE.
 * That text can be a secret: libpq quotes the word after the blank in
 * "password=ab cd". The message goes to the debug log as well as to the
 * application.
 *
 * The mask replaces the text from the first double quote to the last
 * one, because the quoted text can hold a double quote of its own. The
 * "=" that one message quotes before the text is kept.
 */
static void
copy_pqopt_parse_error(char *buf, size_t buflen, const char *errmsg)
{
	static const char missing[] = "missing \"=\" after ";
	const char *first, *last;
	size_t		keep = 0;

	if (strncmp(errmsg, missing, sizeof(missing) - 1) == 0)
		keep = sizeof(missing) - 1;
	first = strchr(errmsg + keep, '"');
	last = strrchr(errmsg + keep, '"');
	if (NULL == first || first == last)
		snprintf(buf, buflen, "%s", errmsg);
	else
		snprintf(buf, buflen, "%.*s\"" REDACTED_CONNINFO_VALUE "%s",
				 (int) (first - errmsg), errmsg, last);
}

static int
LIBPQ_connect(ConnectionClass *self)
{
	CSTR		func = "LIBPQ_connect";
	ConnInfo	*ci = &(self->connInfo);
	char		ret = 0;
	void	   *pqconn = NULL;
	int			pqret;
	int			pversion;
	const	char	**opts = NULL, **vals = NULL;
	size_t		nopts;
	PQconninfoOption	*conninfoOption = NULL, *pqopt;
	int			cnt;
	char		login_timeout_str[20];
	char		keepalive_idle_str[20];
	char		keepalive_interval_str[20];
	char		*errmsg = NULL;
	const	char	*pqopt_str = SAFE_NAME(ci->pqopt);

	MYLOG(0, "connecting to the database using %s as the server\n",
		  self->connInfo.server);
	if (NULL == (conninfoOption = PQconninfoParse(pqopt_str, &errmsg)))
	{
		char emsg[200];

		/* not logged: it may still hold a secret libpq didn't recognize */
		MYLOG(0, "pqopt could not be parsed\n");
		if (errmsg != NULL)
		{
			char	masked[160];

			copy_pqopt_parse_error(masked, sizeof(masked), errmsg);
			SPRINTF_FIXED(emsg, "libpq connection parameter error:%s", masked);
		}
		else
			STRCPY_FIXED(emsg, "memory error? in PQconninfoParse");
		CC_set_error(self, CONN_OPENDB_ERROR, emsg, func);
		goto cleanup;
	}
	if (pqopt_str[0] != '\0')
		log_pqopt_options(conninfoOption);
	/*
	 * Build arrays of keywords & values, for PQconnectDBParams.  Size them
	 * for every keyword pqopt sets, so that none of them is dropped.
	 */
	nopts = PROTOCOL3_FIXED_OPTS + 1;
	for (pqopt = conninfoOption; pqopt->keyword != NULL; pqopt++)
	{
		if (pqopt->val != NULL)
			nopts++;
	}
	opts = (const char **) malloc(nopts * sizeof(*opts));
	vals = (const char **) malloc(nopts * sizeof(*vals));
	if (NULL == opts || NULL == vals)
	{
		CC_set_error(self, CONN_NO_MEMORY_ERROR, "Could not allocate memory for the connection parameters", func);
		goto cleanup;
	}
	cnt = 0;
	if (ci->server[0])
	{
		opts[cnt] = "host";		vals[cnt++] = ci->server;
	}
	if (ci->port[0])
	{
		opts[cnt] = "port";		vals[cnt++] = ci->port;
	}
	if (ci->database[0])
	{
		opts[cnt] = "dbname";	vals[cnt++] = ci->database;
	}
	if (ci->username[0])
	{
		opts[cnt] = "user";		vals[cnt++] = ci->username;
	}
	switch (ci->sslmode[0])
	{
		case '\0':
			/*
			 * SSLmode is not set. libpq prefers a parameter passed here
			 * to the same setting in a service or in the environment.
			 * So do not pass the driver's default when one of them may
			 * set sslmode. The default, disable, would replace the
			 * verify-full of a service, without an error.
			 */
			if (!sslmode_is_left_to_libpq(conninfoOption))
			{
				opts[cnt] = "sslmode";
				vals[cnt++] = DEFAULT_SSLMODE;
			}
			break;
		case SSLLBYTE_VERIFY:
			opts[cnt] = "sslmode";
			switch (ci->sslmode[1])
			{
				case 'f':
					vals[cnt++] = SSLMODE_VERIFY_FULL;
					break;
				case 'c':
					vals[cnt++] = SSLMODE_VERIFY_CA;
					break;
				default:
					vals[cnt++] = ci->sslmode;
			}
			break;
		default:
			opts[cnt] = "sslmode";
			vals[cnt++] = ci->sslmode;
	}
	if (NAME_IS_VALID(ci->password))
	{
		opts[cnt] = "password";	vals[cnt++] = SAFE_NAME(ci->password);
	}
	if (ci->disable_keepalive)
	{
		opts[cnt] = "keepalives";	vals[cnt++] = "0";
	}
	if (self->login_timeout > 0)
	{
		SPRINTF_FIXED(login_timeout_str, "%u", (unsigned int) self->login_timeout);
		opts[cnt] = "connect_timeout";	vals[cnt++] = login_timeout_str;
	}
	if (self->connInfo.keepalive_idle > 0)
	{
		ITOA_FIXED(keepalive_idle_str, self->connInfo.keepalive_idle);
		opts[cnt] = "keepalives_idle";	vals[cnt++] = keepalive_idle_str;
	}
	if (self->connInfo.keepalive_interval > 0)
	{
		ITOA_FIXED(keepalive_interval_str, self->connInfo.keepalive_interval);
		opts[cnt] = "keepalives_interval";	vals[cnt++] = keepalive_interval_str;
	}
	if (conninfoOption != NULL)
	{
		const char *keyword, *val;
		int j;
		for (pqopt = conninfoOption; (keyword = pqopt->keyword) != NULL; pqopt++)
		{
			if ((val = pqopt->val) != NULL)
			{
				for (j = 0; j < cnt; j++)
				{
					if (stricmp(opts[j], keyword) == 0)
					{
						char emsg[100];

						/* the same value again: already in the arrays */
						if (vals[j] != NULL && strcmp(vals[j], val) == 0)
							break;
						SPRINTF_FIXED(emsg, "%s parameter in pqopt option conflicts with other ordinary option", keyword);
						CC_set_error(self, CONN_OPENDB_ERROR, emsg, func);
						goto cleanup;
					}
				}
				if (j >= cnt && (size_t) cnt < nopts - 1)
				{
					opts[cnt] = keyword; vals[cnt++] = val;
				}
			}
		}
	}
	opts[cnt] = vals[cnt] = NULL;
	/* Ok, we're all set to connect */

	if (get_qlog() > 0 || get_mylog() > 0)
	{
		const char **popt, **pval;

		QLOG(0, "PQconnectdbParams:");
		for (popt = opts, pval = vals; *popt; popt++, pval++)
		{
			if (conninfo_value_is_secret(conninfoOption, *popt))
				QPRINTF(0, " %s='%s'", *popt, REDACTED_CONNINFO_VALUE);
			else
				QPRINTF(0, " %s='%s'", *popt, *pval);
		}
		QPRINTF(0, "\n");
	}
	pqconn = PQconnectdbParams(opts, vals, FALSE);
	if (!pqconn)
	{
		CC_set_error(self, CONN_OPENDB_ERROR, "PQconnectdb error", func);
		goto cleanup;
	}
	self->pqconn = pqconn;

	pqret = PQstatus(pqconn);
	if (pqret == CONNECTION_BAD && PQconnectionNeedsPassword(pqconn))
	{
		const char	*errmsg;

		MYLOG(0, "password retry\n");
		errmsg = PQerrorMessage(pqconn);
		CC_set_error(self, CONNECTION_SERVER_NOT_REACHED, errmsg, func);
		QLOG(0, "PQfinish: %p\n", pqconn);
		PQfinish(pqconn);
		self->pqconn = NULL;
		self->connInfo.password_required = TRUE;
		ret = -1;
		goto cleanup;
	}

	if (CONNECTION_OK != pqret)
	{
		const char	*errmsg;
MYLOG(DETAIL_LOG_LEVEL, "status=%d\n", pqret);
		errmsg = PQerrorMessage(pqconn);
		CC_set_error(self, CONNECTION_SERVER_NOT_REACHED, errmsg, func);
		MYLOG(0, "Could not establish connection to the database; LIBPQ returned -> %s\n", errmsg);
		goto cleanup;
	}

	MYLOG(0, "libpq connection to the database established.\n");
	pversion = PQprotocolVersion(pqconn);
	if (pversion < 3)
	{
		MYLOG(0, "Protocol version %d is not supported\n", pversion);
		goto cleanup;
	}
	MYLOG(0, "protocol=%d\n", pversion);

	pversion = PQserverVersion(pqconn);
	self->pg_version_major = pversion / 10000;
	if (self->pg_version_major >= 10)
	{
		self->pg_version_minor = pversion % 10000;
		SPRINTF_FIXED(self->pg_version, "%d.%d.0", self->pg_version_major, self->pg_version_minor);
	}
	else
	{
		self->pg_version_minor = (pversion % 10000) / 100;
		SPRINTF_FIXED(self->pg_version, "%d.%d.%d", self->pg_version_major, self->pg_version_minor, pversion % 100);
	}

	MYLOG(0, "Server version=%s\n", self->pg_version);

	if (!CC_get_username(self)[0])
	{
		MYLOG(0, "PQuser=%s\n", PQuser(pqconn));
		STRCPY_FIXED(self->connInfo.username, PQuser(pqconn));
	}

	ret = 1;

cleanup:
	if (errmsg != NULL)
		PQfreemem(errmsg);	/* libpq's allocation, not the driver's */
	free(opts);
	free(vals);
	PQconninfoFree(conninfoOption);
	if (ret != 1)
	{
		if (self->pqconn)
		{
			QLOG(0, "PQfinish: %p\n", self->pqconn);
			PQfinish(self->pqconn);
		}
		self->pqconn = NULL;
	}

	MYLOG(0, "leaving %d\n", ret);
	return ret;
}

int
CC_send_cancel_request(ConnectionClass *conn)
{
	int	ret = 0;
	char	errbuf[256];
	void	*cancel = NULL;

	if (!conn)
		return FALSE;
	/*
	 * SQLCancel runs in another thread than the call it cancels, which may
	 * finish pqconn meanwhile. CC_on_abort() and CC_cleanup() clear pqconn
	 * under CONNLOCK before they finish it, so it is read under that lock.
	 * PQgetCancel() copies what the cancel request needs, so the request
	 * itself is sent without the lock.
	 */
	CONNLOCK_ACQUIRE(conn);
	if (conn->pqconn)
		cancel = PQgetCancel(conn->pqconn);
	CONNLOCK_RELEASE(conn);
	if (!cancel)
		return FALSE;
	ret = PQcancel(cancel, errbuf, sizeof(errbuf));
	PQfreeCancel(cancel);
	if (1 == ret)
		return TRUE;
	else
		return FALSE;
}

const char *CurrCat(const ConnectionClass *conn)
{
	/*
	 * Returning the database name causes problems in MS Query. It
	 * generates query like: "SELECT DISTINCT a FROM byronnbad3
	 * bad3"
	 */
	if (isMsQuery())	/* MS Query */
		return NULL;
	return conn->connInfo.database;
}

const char *CurrCatString(const ConnectionClass *conn)
{
	const char *cat = CurrCat(conn);

	if (!cat)
		cat = NULL_STRING;
	return cat;
}

/*------
 *	Create a null terminated lower-case string if the
 *	original string contains upper-case characters.
 *	The SQL_NTS length is considered.
 *	Return NULL, so that the name is used as given, when the server folds
 *	it in a way the driver can't (see CC_cannot_fold_identifier()).
 *------
 */
SQLCHAR *
make_lstring_ifneeded(ConnectionClass *conn, const SQLCHAR *s, ssize_t len, BOOL ifallupper)
{
	ssize_t	length = len;
	char	   *str = NULL;
	const char *ccs = (const char *) s;

	if (s && (len > 0 || (len == SQL_NTS && (length = strlen(ccs)) > 0)))
	{
		int	i;
		UCHAR tchar;
		encoded_str encstr;

		if (CC_cannot_fold_identifier(conn, ccs, length))
			return NULL;
		make_encoded_str(&encstr, conn, ccs);
		for (i = 0; i < length; i++)
		{
			tchar = encoded_nextchar(&encstr);
			if (MBCS_NON_ASCII(encstr))
				continue;
			if (ifallupper && islower(tchar))
			{
				if (str)
				{
					free(str);
					str = NULL;
				}
				break;
			}
			if (IDENT_TOLOWER(tchar) != tchar)
			{
				if (!str)
				{
					str = malloc(length + 1);
					if (!str) return NULL;
					memcpy(str, s, length);
					str[length] = '\0';
				}
				str[i] = IDENT_TOLOWER(tchar);
			}
		}
	}

	return (SQLCHAR *) str;
}

/*
 *	Concatenate a single formatted argument to a given buffer handling the SQL_NTS thing.
 *	"fmt" must contain somewhere in it the single form '%.*s'.
 *	This is heavily used in creating queries for info routines (SQLTables, SQLColumns).
 *	This routine could be modified to use vsprintf() to handle multiple arguments.
 */
static int
my_str(char *buf, int buflen, const char *fmt, const char *s, ssize_t len)
{
	if (s && (len > 0 || (len == SQL_NTS && *s != 0)))
	{
		size_t	length = (len > 0) ? len : strlen(s);

		return snprintf(buf, buflen, fmt, length, s);
	}
	buf[0] = '\0';
	return 0;
}

int
schema_str(char *buf, int buflen, const SQLCHAR *s, SQLLEN len, BOOL table_is_valid, ConnectionClass *conn)
{
	CSTR	fmt = "%.*s";

	buf[0] = '\0';
	if (!s || 0 == len)
	{
		/*
		 * Note that this driver assumes the implicit schema is
		 * the CURRENT_SCHEMA() though it doesn't worth the
		 * naming.
		 */
		if (table_is_valid)
		{
			char	*curschema = CC_get_current_schema(conn);
			int	ret = my_str(buf, buflen, fmt, curschema, SQL_NTS);

			if (curschema)
				free(curschema);
			return ret;
		}
		return 0;
	}
	return my_str(buf, buflen, fmt, (char *) s, len);
}

/*
 *	Append fmt filled in with the length and the bytes of s, and with s1
 *	ahead of them when it is given. An absent or empty s leaves buf as it
 *	is.
 */
static void
my_appendPQExpBuffer1(PQExpBufferData *buf, const char *fmt, const char *s1, const char *s)
{
	if (s && s[0] != '\0')
	{
		ssize_t	length = strlen(s);

		if (s1)
			appendPQExpBuffer(buf, fmt, s1, length, s);
		else
			appendPQExpBuffer(buf, fmt, length, s);
	}
}

void
schema_appendPQExpBuffer1(PQExpBufferData *buf, const char *fmt, const char *s1, const char *curschema_cond, const char *s, BOOL table_is_valid)
{
	if (!s || s[0] == '\0')
	{
		/*
		 * No schema was given, so the current one is meant. Let the server
		 * compare against current_schema() rather than name the schema
		 * here: a name the driver asked for before the query can be out
		 * of date when the query runs, and there is none at all when
		 * current_schema() is NULL, which is every session whose
		 * search_path names no existing schema. Without a name the
		 * condition would be left out of the query, which would then
		 * match a relation of that name in any schema, another session's
		 * temporary table included.
		 *
		 * current_schema() is NULL for such a session, so the condition
		 * matches no row, which is the safe answer rather than a wrong
		 * one.
		 */
		if (table_is_valid)
			appendPQExpBufferStr(buf, curschema_cond);
		return;
	}
	my_appendPQExpBuffer1(buf, fmt, s1, s);
}

#ifdef	_HANDLE_ENLIST_IN_DTC_
	/*
	 *	Export the following functions so that the pgenlist dll
	 *	can handle ConnectionClass objects as opaque ones.
	 */

#define	_PGDTC_FUNCS_IMPLEMENT_
#include "connexp.h"

#define	SYNC_AUTOCOMMIT(conn)								\
	(SQL_AUTOCOMMIT_OFF != conn->autocommit_public ?		\
	 (conn->transact_status |= CONN_IN_AUTOCOMMIT) :		\
	 (conn->transact_status &= ~CONN_IN_AUTOCOMMIT))

/*
 * Copy the sslmode of the connection to buf: SSLmode if it is set, otherwise
 * the mode libpq took from its service or from PGSSLMODE. The MSDTC process
 * has a different environment and account, so it cannot look that mode up
 * itself. An empty SSLmode there means the driver's default, disable.
 * Return FALSE, with buf empty, when neither of them gives a mode.
 */
static BOOL
CC_get_sslmode_in_effect(const ConnectionClass *conn, char *buf, size_t bufsize)
{
	const ConnInfo *ci = &(conn->connInfo);
	PQconninfoOption *options, *option;
	BOOL	found = FALSE;

	buf[0] = '\0';
	if (ci->sslmode[0])
	{
		strncpy_null(buf, ci->sslmode, bufsize);
		return TRUE;
	}
	if (NULL == conn->pqconn ||
	    NULL == (options = PQconninfo(conn->pqconn)))
		return FALSE;
	for (option = options; option->keyword; option++)
	{
		if (strcmp(option->keyword, "sslmode") != 0)
			continue;
		if (NULL != option->val && option->val[0] != '\0' &&
		    strlen(option->val) < bufsize)
		{
			strncpy_null(buf, option->val, bufsize);
			found = TRUE;
		}
		break;
	}
	PQconninfoFree(options);
	return found;
}

DLL_DECLARE void PgDtc_create_connect_string(void *self, char *connstr, int strsize)
{
	ConnectionClass	*conn = (ConnectionClass *) self;
	ConnInfo *ci = &(conn->connInfo);
	const char *drivername = ci->drivername;
	char	xaOptStr[32];
	char	encoded_pwd[LARGE_REGISTRY_LEN];
	char	sslmode[sizeof(ci->sslmode)];
	char	unbraced[sizeof(ci->drivername)];
	const char *pqopt;
	int	olen;
	size_t	namelen;

#if defined(_WIN32) && !defined(_WIN64)
	/*
	 * If this is an x86 driver running on an x64 host then the driver name
	 * passed to MSDTC must be the (x64) driver but the client app will be
	 * using the 32-bit driver name. So MSDTC.exe will fail to find the driver
	 * and we'll fail to recover XA transactions.
	 *
	 * IsWow64Process(...) would be the ideal function for this, but is only
	 * available on Windows 6+ (Vista/2k8). We'd use GetNativeSystemInfo, which
	 * is supported on XP and 2k3, instead, but that won't link with older
	 * SDKs.
	 *
	 * It's impler to just test the PROCESSOR_ARCHITEW6432 environment
	 * variable.
	 *
	 * See http://www.postgresql.org/message-id/53A45B59.70303@2ndquadrant.com
	 * for details on this issue.
	 */
	const char * const procenv = getenv("PROCESSOR_ARCHITEW6432");
	if (procenv != NULL && strcmp(procenv, "AMD64") == 0)
	{
		/*
		 * We're a 32-bit binary running under SysWow64 on a 64-bit host and need
		 * to pass a different driver name.
		 *
		 * To avoid playing memory management games, just return a different
		 * string constant depending on the unicode-ness of the driver.
		 *
		 * It probably doesn't matter whether we use the Unicode or ANSI driver
		 * for the XA transaction manager, but pick the same as the client driver
		 * to keep things as similar as possible.
		 */
		if (strcmp(drivername, DBMS_NAME) == 0)
#ifdef UNICODE_SUPPORT
		drivername = DBMS_NAME_UNICODE"(x64)";
#else
		drivername = DBMS_NAME_ANSI"(x64)";
#endif
	}
#endif // _WIN32 &&  !_WIN64

	/*
	 * A name given as Driver={name} is stored with its braces, and the
	 * open string puts the name in braces of its own. Take the stored
	 * pair off. A brace inside the name is refused below.
	 */
	namelen = strlen(drivername);
	if (namelen >= 2 && '{' == drivername[0] &&
	    '}' == drivername[namelen - 1])
	{
		memcpy(unbraced, drivername + 1, namelen - 2);
		unbraced[namelen - 2] = '\0';
		drivername = unbraced;
	}

	*connstr = '\0';
	if (0 >= ci->xa_opt)	return;
	switch (ci->xa_opt)
	{
		case DTC_CHECK_LINK_ONLY:
		case DTC_CHECK_BEFORE_LINK:
			SPRINTF_FIXED(xaOptStr, KEYWORD_DTC_CHECK "=0;");
			break;
		case DTC_CHECK_RM_CONNECTION:
			SPRINTF_FIXED(xaOptStr, KEYWORD_DTC_CHECK "=1;");
			break;
		default:
			*xaOptStr = '\0';
			break;
	}
	/*
	 * pgxalib splits this string at ';' and hands each keyword=value pair
	 * to SQLDriverConnect() as it is.  The password was decoded when the
	 * application connected, so percent-encode it again, as
	 * makeConnectString() does; copyConnAttributes() decodes it back.
	 */
	encode(ci->password, encoded_pwd, sizeof(encoded_pwd));
	/*
	 * The other values are pasted as they are, and the open string has no
	 * way to escape them, so leave the string empty (enlistment then
	 * fails) if one of them would end its item early. pqopt goes in
	 * braces, which pgxalib ends at the first '}' without unescaping.
	 *
	 * pqopt must be passed on: it carries libpq settings such as
	 * channel_binding and require_auth, and without them pgxalib's own
	 * connections (recovery, commit, rollback) would log in with less
	 * protection than the application's.
	 */
	pqopt = SAFE_NAME(ci->pqopt);
	/*
	 * pgxalib's connections must use the sslmode of this connection.
	 * Without a known mode leave the string empty: an empty SSLmode
	 * would let them send the password without TLS.
	 */
	if (!CC_get_sslmode_in_effect(conn, sslmode, sizeof(sslmode)))
		return;
	if (strpbrk(drivername, "{}") ||
	    strpbrk(ci->server, ";{}") || strpbrk(ci->port, ";{}") ||
	    strpbrk(ci->database, ";{}") || strpbrk(ci->username, ";{}") ||
	    strpbrk(sslmode, ";{}") || strpbrk(pqopt, "{}"))
		return;
	olen = snprintf(connstr, strsize,
			 "DRIVER={%s};%s"
			 "SERVER=%s;PORT=%s;DATABASE=%s;"
			 "UID=%s;PWD=%s;" ABBR_SSLMODE "=%s%s%s%s",
			 drivername, xaOptStr,
			 ci->server, ci->port, ci->database, ci->username,
			 encoded_pwd, sslmode,
			 pqopt[0] ? ";" INI_PQOPT "={" : "", pqopt, pqopt[0] ? "}" : ""
		);
	if (olen < 0 || olen >= strsize)	/* don't register a truncated string */
		*connstr = '\0';
	return;
}

#define SECURITY_WIN32
#include <security.h>
DLL_DECLARE int PgDtc_is_recovery_available(void *self, char *reason, int rsize)
{
	ConnectionClass	*conn = (ConnectionClass *) self;
	ConnInfo *ci = &(conn->connInfo);
	int	ret = -1;	// inknown
	LONG	nameSize;
	char	loginUser[256];
	BOOL	outReason = FALSE;
	BOOL	doubtRootCert = TRUE, doubtCert = TRUE;
	char	sslmode[sizeof(ci->sslmode)];
	const char *delim;

	/*
	 *	Root certificate is used?
	 */
	if (NULL != reason &&
	    rsize > 0)
		outReason = TRUE;
	/*
	 *	Root certificate is used?
	 */
	doubtRootCert = FALSE;
	CC_get_sslmode_in_effect(conn, sslmode, sizeof(sslmode));
	if (0 == stricmp(sslmode, SSLMODE_VERIFY_CA) ||
	    0 == stricmp(sslmode, SSLMODE_VERIFY_FULL))
	{
		if (outReason)
			strncpy_null(reason, "sslmode verify-[ca|full]", rsize);
		return 0;
	}

	/*
	 * Did we use SSL client certificate, SSPI, Kerberos or similar
	 * authentication methods?
	 */
	doubtCert = FALSE;
#ifdef HAVE_PQSSLINUSE
	if (PQsslInUse(conn->pqconn))
#else
	if (PQgetssl(conn->pqconn) != NULL)
#endif
		doubtCert = TRUE;

	nameSize = sizeof(loginUser);
	if (GetUserNameEx(NameUserPrincipal, loginUser, &nameSize))
	{
		MYLOG(0, "loginUser=%s\n", loginUser);
	}
	else
	{
		int err = GetLastError();
		switch (err)
		{
			case ERROR_NONE_MAPPED:
				MYLOG(0, "The user name is unavailable in the specified format\n");
				break;
			case ERROR_NO_SUCH_DOMAIN:
				MYLOG(0, "The domain controller is unavailable to perform the lookup\n");
				break;
			case ERROR_MORE_DATA:
				MYLOG(0, "The buffer is too small\n");
				break;
			default:
				MYLOG(0, "GetUserNameEx error=%d\n", err);
				break;
		}
	}

	ret = 1;
	if (outReason)
		*reason = '\0';
	delim = "";
	if (doubtRootCert)
	{
		if (outReason)
			snprintf(reason, rsize, "%s%ssslmode verify-[ca|full]", reason, delim);
		delim = ", ";
		ret = -1;
	}
	if (doubtCert)
	{
		if (outReason)
			snprintf(reason, rsize, "%s%scertificate", reason, delim);
		delim = ", ";
		ret = -1;
	}
	return ret;
}

DLL_DECLARE void PgDtc_set_async(void *self, void *async)
{
	ConnectionClass	*conn = (ConnectionClass *) self;

	if (!conn)	return;
	CONNLOCK_ACQUIRE(conn);
	if (NULL != async)
	{
		CC_set_autocommit(conn, FALSE);
		CC_no_dtc_rolled_back(conn);
	}
	else
		SYNC_AUTOCOMMIT(conn);
	conn->asdum = async;
	CONNLOCK_RELEASE(conn);
}

DLL_DECLARE void	*PgDtc_get_async(void *self)
{
	ConnectionClass *conn = (ConnectionClass *) self;

	return conn->asdum;
}

DLL_DECLARE void PgDtc_set_property(void *self, int property, void *value)
{
	ConnectionClass *conn = (ConnectionClass *) self;

	CONNLOCK_ACQUIRE(conn);
	switch (property)
	{
		case inprogress:
			if (NULL != value)
				CC_set_dtc_executing(conn);
			else
				CC_no_dtc_executing(conn);
			break;
		case enlisted:
			/*
			 * Enlisting or unenlisting takes the connection out of the
			 * aborted transaction, so clear DTC_ABORTED.
			 */
			CC_no_dtc_aborted(conn);
			if (NULL != value)
				CC_set_dtc_enlisted(conn);
			else
				CC_no_dtc_enlisted(conn);
			break;
		case prepareRequested:
			if (NULL != value)
				CC_set_dtc_prepareRequested(conn);
			else
				CC_no_dtc_prepareRequested(conn);
			break;
		case abortedWhileEnlisted:
			/*
			 * Set DTC_ABORTED only on a connection that the application
			 * has not unenlisted yet. The driver refuses work on
			 * such a connection with DTC_ABORTED_ERRMSG until the
			 * application unenlists it, enlists it in another
			 * transaction or disconnects.
			 */
			if (NULL == value)
				CC_no_dtc_aborted(conn);
			else if (CC_is_dtc_enlisted(conn))
				CC_set_dtc_aborted(conn);
			break;
	}
	CONNLOCK_RELEASE(conn);
}

DLL_DECLARE void PgDtc_set_error(void *self, const char *message, const char *func)
{
	ConnectionClass *conn = (ConnectionClass *) self;

	CC_set_error(conn, CONN_UNSUPPORTED_OPTION, message, func);
}

DLL_DECLARE int PgDtc_get_property(void *self, int property)
{
	ConnectionClass *conn = (ConnectionClass *) self;
	int	ret;

	CONNLOCK_ACQUIRE(conn);
	switch (property)
	{
		case inprogress:
			ret = CC_is_dtc_executing(conn);
			break;
		case enlisted:
			ret = CC_is_dtc_enlisted(conn);
			break;
		case inTrans:
			ret = CC_is_in_trans(conn);
			break;
		case errorNumber:
			ret = CC_get_errornumber(conn);
			break;
		case idleInGlobalTransaction:
			ret = CC_is_idle_in_global_transaction(conn);
			break;
		case connected:
			ret = (CONN_CONNECTED == conn->status);
			break;
		case prepareRequested:
			ret = CC_is_dtc_prepareRequested(conn);
			break;
		case rolledBack:
			ret = CC_is_dtc_rolled_back(conn);
			break;
		case abortedWhileEnlisted:
			ret = CC_is_dtc_aborted(conn);
			break;
	}
	CONNLOCK_RELEASE(conn);
	return ret;
}

DLL_DECLARE BOOL PgDtc_connect(void *self)
{
	CSTR	func = "PgDtc_connect";
	ConnectionClass *conn = (ConnectionClass *) self;

	if (CONN_CONNECTED == conn->status)
		return TRUE;
	if (CC_connect(conn, NULL) <= 0)
	{
		/* Error messages are filled in */
		CC_log_error(func, "Error on CC_connect", conn);
		return FALSE;
	}
	return TRUE;
}

DLL_DECLARE void PgDtc_free_connect(void *self)
{
	ConnectionClass *conn = (ConnectionClass *) self;

	PGAPI_FreeConnect(conn);
}

DLL_DECLARE BOOL PgDtc_one_phase_operation(void *self, int operation)
{
	ConnectionClass *conn = (ConnectionClass *) self;
	BOOL	ret, is_in_progress = CC_is_dtc_executing(conn);

	if (!is_in_progress)
		CC_set_dtc_executing(conn);
	switch (operation)
	{
		case ONE_PHASE_COMMIT:
			ret = CC_commit(conn);
			break;
		default:
			ret = CC_abort(conn);
			break;
	}

	if (!is_in_progress)
		CC_no_dtc_executing(conn);

	return ret;
}

DLL_DECLARE BOOL
PgDtc_two_phase_operation(void *self, int operation, const char *gxid)
{
	ConnectionClass *conn = (ConnectionClass *) self;
	QResultClass	*qres;
	BOOL	ret = TRUE;
	BOOL	was_in_trans = CC_is_in_trans(conn);
	char		cmd[512];

	switch (operation)
	{
		case PREPARE_TRANSACTION:
			SPRINTF_FIXED(cmd, "PREPARE TRANSACTION '%s'", gxid);
			break;
		case COMMIT_PREPARED:
			SPRINTF_FIXED(cmd, "COMMIT PREPARED '%s'", gxid);
			break;
		case ROLLBACK_PREPARED:
			SPRINTF_FIXED(cmd, "ROLLBACK PREPARED '%s'", gxid);
			break;
	}

	qres = CC_send_query(conn, cmd, NULL, 0, NULL);
	if (!QR_command_maybe_successful(qres))
		ret = FALSE;
	/*
	 * PREPARE TRANSACTION of a transaction that had already failed
	 * succeeds with the tag ROLLBACK, as COMMIT does: the work is gone.
	 * The server sends the same tag when no transaction was open, and an
	 * enlisted session that ran no statements keeps its yes vote.
	 */
	else if (PREPARE_TRANSACTION == operation && was_in_trans &&
			 QR_command_rolled_back(qres))
	{
		CC_set_error(conn, CONN_EXEC_ERROR,
					 "The transaction had failed and was rolled back "
					 "instead of prepared", __FUNCTION__);
		ret = FALSE;
	}
	QR_Destructor(qres);
	return ret;
}

DLL_DECLARE BOOL
PgDtc_lock_cntrl(void *self, BOOL acquire, BOOL bTrial)
{
	ConnectionClass *conn = (ConnectionClass *) self;
	BOOL	ret = TRUE;

	if (acquire)
		if (bTrial)
			ret = TRY_ENTER_CONN_CS(conn);
		else
			ENTER_CONN_CS(conn);
	else
		LEAVE_CONN_CS(conn);

	return ret;
}

static ConnectionClass *
CC_Copy(const ConnectionClass *conn)
{
	ConnectionClass	*newconn = CC_alloc();

	if (newconn)
	{
		memcpy(newconn, conn, sizeof(ConnectionClass));
		CC_lockinit(newconn);
	}
	return newconn;
}

DLL_DECLARE void *
PgDtc_isolate(void *self, DWORD option)
{
	BOOL	disposingConn = (0 != (disposingConnection & option));
	ConnectionClass *sconn = (ConnectionClass *) self, *newconn = NULL;

	if (0 == (useAnotherRoom & option))
	{
		HENV	henv = sconn->henv;

		CC_cleanup(sconn, TRUE);
		if (newconn = CC_Copy(sconn), NULL == newconn)
			return newconn;
		MYLOG(0, "newconn=%p from %p\n", newconn, sconn);
		CC_initialize(sconn, FALSE);
		if (!disposingConn)
			CC_copy_conninfo(&sconn->connInfo, &newconn->connInfo);
		CC_initialize_pg_version(sconn);
		sconn->henv = henv;
		newconn->henv = NULL;
		SYNC_AUTOCOMMIT(sconn);
		return newconn;
	}
	newconn = CC_Constructor();
	if (!newconn) return NULL;
	CC_copy_conninfo(&newconn->connInfo, &sconn->connInfo);
	CC_initialize_pg_version(newconn);
	newconn->asdum = sconn->asdum;
	newconn->gTranInfo = sconn->gTranInfo;
	CC_set_dtc_isolated(newconn);
	sconn->asdum = NULL;
	SYNC_AUTOCOMMIT(sconn);
	CC_set_dtc_clear(sconn);
	MYLOG(0, "generated connection=%p with %p\n", newconn, newconn->asdum);

	return newconn;
}

#endif /* _HANDLE_ENLIST_IN_DTC_ */

BOOL
CC_set_transact(ConnectionClass *self, UInt4 isolation)
{
	char *query;
	QResultClass *res;
	BOOL	bShow = FALSE;

	if (PG_VERSION_LT(self, 8.0) &&
		(isolation == SQL_TXN_READ_UNCOMMITTED ||
		 isolation == SQL_TXN_REPEATABLE_READ))
	{
		CC_set_error(self, CONN_NOT_IMPLEMENTED_ERROR, "READ_UNCOMMITTED or REPEATABLE_READ is not supported by the server", __FUNCTION__);
		return FALSE;
	}

	switch (isolation)
	{
		case SQL_TXN_SERIALIZABLE:
			query = "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL SERIALIZABLE";
						break;
		case SQL_TXN_REPEATABLE_READ:
			query = "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL REPEATABLE READ";
			break;
		case SQL_TXN_READ_UNCOMMITTED:
			query = "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL READ UNCOMMITTED";
			break;
		default:
			query = "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL READ COMMITTED";
			break;
	}
	if (self->default_isolation == 0)
		bShow = TRUE;
	if (bShow)
		res = CC_send_query_append(self, ISOLATION_SHOW_QUERY, NULL, READ_ONLY_QUERY, NULL, query).first;
	else
		res = CC_send_query(self, query, NULL, READ_ONLY_QUERY, NULL);
	if (!QR_command_maybe_successful(res))
	{
		CC_set_error(self, CONN_EXEC_ERROR, "ISOLATION change request to the server error", __FUNCTION__);
		QR_Destructor(res);
		return FALSE;
	}
	if (bShow)
		handle_show_results(res);
	QR_Destructor(res);
	self->server_isolation = isolation;

	return TRUE;
}

