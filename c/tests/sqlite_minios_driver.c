/* MiniOS MiniCC SQLite differential driver.
 *
 * 100% original MIT code.  The same source is compiled by host Clang and by
 * MiniCC into SQLITE.BIN and must print byte-identical output.
 *
 * The database is entirely in memory (":memory:"), so the VFS below never
 * touches any file: it only satisfies sqlite3_initialize()'s need for a
 * default VFS.  Randomness is seeded deterministically.
 *
 * The stub block below satisfies the generated parser's unconditional switch
 * arms for SQL statements whose implementation is compiled out by the
 * SQLITE_OMIT_* configuration (ALTER TABLE, VIEW, ATTACH, ANALYZE, REINDEX,
 * VACUUM, PRAGMA, VIRTUAL TABLE).  SQLite's own parser dispatches those opcodes
 * even when the feature is omitted, which otherwise leaves undefined symbols.
 * The paths are unreachable at run time.  The Level-B build also defines
 * SQLITE_PRIVATE empty so these out-of-line stubs can bind.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "sqlite3.h"

#ifdef MINICC_GUEST
#include <minios.h>
#endif

/* Every diagnostic goes through out() so the MiniOS build writes to COM1
 * while the host build writes to stdout. */
static void out(const char *fmt, ...)
{
    char buf[768];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if (n >= (int)sizeof(buf))
        n = (int)sizeof(buf) - 1;
#ifdef MINICC_GUEST
    (void)minios_serial_write(buf, (unsigned int)n);
#else
    if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n)
        return;
#endif
}

/* ------------------------------------------------------------------ */
/* Stubs for parser rules whose implementations are removed by the     */
/* SQLITE_OMIT_* switches (these code paths are unreachable).          */
/* ------------------------------------------------------------------ */
#ifdef SQLITE_MINIOS_STUBS
void sqlite3AlterBeginAddColumn(void) {}
void sqlite3AlterFinishAddColumn(void) {}
void sqlite3AlterRenameTable(void) {}
void sqlite3Analyze(void) {}
void sqlite3Attach(void) {}
void sqlite3CreateView(void) {}
void sqlite3Detach(void) {}
void sqlite3Pragma(void) {}
void sqlite3Reindex(void) {}
void sqlite3Vacuum(void) {}
void sqlite3VtabArgExtend(void) {}
void sqlite3VtabArgInit(void) {}
void sqlite3VtabBeginParse(void) {}
void sqlite3VtabFinishParse(void) {}
#endif

/* ------------------------------------------------------------------ */
/* Minimal in-memory-only VFS                                          */
/* ------------------------------------------------------------------ */
static int vfs_open(sqlite3_vfs *v, const char *name, sqlite3_file *f,
                    int flags, int *out_flags)
{
    (void)v; (void)name; (void)f; (void)flags;
    if (out_flags)
        *out_flags = 0;
    return SQLITE_CANTOPEN;
}

static int vfs_delete(sqlite3_vfs *v, const char *name, int sync_dir)
{
    (void)v; (void)name; (void)sync_dir;
    return SQLITE_IOERR_DELETE;
}

static int vfs_access(sqlite3_vfs *v, const char *name, int flags, int *res)
{
    (void)v; (void)name; (void)flags;
    if (res)
        *res = 0;
    return SQLITE_OK;
}

static int vfs_fullpath(sqlite3_vfs *v, const char *name, int n, char *out)
{
    int i = 0;
    (void)v;
    if (!out || n <= 0)
        return SQLITE_OK;
    while (name && name[i] && i < n - 1) {
        out[i] = name[i];
        i++;
    }
    out[i] = '\0';
    return SQLITE_OK;
}

static int vfs_random(sqlite3_vfs *v, int n, char *out)
{
    unsigned int s = 0x2545F491u;
    int i;
    (void)v;
    for (i = 0; i < n; i++) {
        s = s * 1103515245u + 12345u;
        out[i] = (char)(s >> 16);
    }
    return n;
}

static int vfs_sleep(sqlite3_vfs *v, int us)
{
    (void)v; (void)us;
    return 0;
}

static int vfs_time(sqlite3_vfs *v, double *out)
{
    (void)v;
    if (out)
        *out = 2440587.5;
    return SQLITE_OK;
}

static int vfs_err(sqlite3_vfs *v, int n, char *msg)
{
    (void)v;
    if (msg && n > 0)
        msg[0] = '\0';
    return 0;
}

static sqlite3_vfs g_vfs = {
    1,
    sizeof(sqlite3_file),
    512,
    0,
    "minios-mem",
    0,
    vfs_open,
    vfs_delete,
    vfs_access,
    vfs_fullpath,
    0,
    0,
    0,
    0,
    vfs_random,
    vfs_sleep,
    vfs_time,
    vfs_err,
    0
};

int sqlite3_os_init(void)
{
    return sqlite3_vfs_register(&g_vfs, 1);
}

int sqlite3_os_end(void)
{
    return SQLITE_OK;
}

/* ------------------------------------------------------------------ */
/* Deterministic query output                                          */
/* ------------------------------------------------------------------ */
static const char *g_tag = "?";

static int row_cb(void *unused, int ncol, char **vals, char **names)
{
    int i;
    (void)unused;
    (void)names;
    out("%s", g_tag);
    for (i = 0; i < ncol; i++)
        out("|%s", vals[i] ? vals[i] : "NULL");
    out("\n");
    return 0;
}

static int q(sqlite3 *db, const char *tag, const char *sql)
{
    char *err = 0;
    int rc;
    g_tag = tag;
    rc = sqlite3_exec(db, sql, row_cb, 0, &err);
    if (rc != SQLITE_OK) {
        out("ERR %s rc=%d %s\n", tag, rc, err ? err : "?");
        if (err)
            sqlite3_free(err);
        return rc;
    }
    out("OK %s\n", tag);
    return 0;
}

int main(void)
{
    sqlite3 *db = 0;
    int rc;

    out("__MINICC_BEGIN__\n");
    out("SQLITE-VERSION %s\n", sqlite3_libversion());
    rc = sqlite3_open(":memory:", &db);
    out("OPEN rc=%d\n", rc);
    if (rc != SQLITE_OK || !db) {
        out("ABORT\n");
        return 1;
    }

    if (q(db, "DDL1",
          "CREATE TABLE departments("
          "id INTEGER PRIMARY KEY, name TEXT NOT NULL, budget REAL,"
          "location TEXT)") != 0)
        return 1;
    if (q(db, "DDL2",
          "CREATE TABLE employees("
          "id INTEGER PRIMARY KEY, name TEXT NOT NULL, dept_id INTEGER,"
          "salary REAL, age INTEGER, rating INTEGER, manager_id INTEGER,"
          "notes TEXT)") != 0)
        return 1;
    if (q(db, "DDL3", "CREATE INDEX idx_emp_name ON employees(name)") != 0)
        return 1;
    if (q(db, "DDL4", "CREATE INDEX idx_emp_dept ON employees(dept_id)") != 0)
        return 1;

    if (q(db, "DEPT1", "INSERT INTO departments VALUES"
          "(1,'Engineering',1200000.00,'North')") != 0) return 1;
    if (q(db, "DEPT2", "INSERT INTO departments VALUES"
          "(2,'Sales',800000.50,'South')") != 0) return 1;
    if (q(db, "DEPT3", "INSERT INTO departments VALUES"
          "(3,'Support',250000.25,'East')") != 0) return 1;
    if (q(db, "DEPT4", "INSERT INTO departments VALUES"
          "(4,'Research',NULL,'West')") != 0) return 1;

    if (q(db, "EMP1", "INSERT INTO employees VALUES"
          "(1,'Alice',1,95000.00,34,5,0,'lead')") != 0) return 1;
    if (q(db, "EMP2", "INSERT INTO employees VALUES"
          "(2,'Bob',1,72000.50,28,-2,1,'dev')") != 0) return 1;
    if (q(db, "EMP3", "INSERT INTO employees VALUES"
          "(3,'Carol',1,88000.75,41,4,1,NULL)") != 0) return 1;
    if (q(db, "EMP4", "INSERT INTO employees VALUES"
          "(4,'Dave',2,61000.00,23,1,5,'junior')") != 0) return 1;
    if (q(db, "EMP5", "INSERT INTO employees VALUES"
          "(5,'Eve',2,73000.25,37,3,5,'senior')") != 0) return 1;
    if (q(db, "EMP6", "INSERT INTO employees VALUES"
          "(6,'Frank',3,45000.00,29,0,7,'tier1')") != 0) return 1;
    if (q(db, "EMP7", "INSERT INTO employees VALUES"
          "(7,'Grace',3,47000.50,31,2,7,'tier2')") != 0) return 1;
    if (q(db, "EMP8", "INSERT INTO employees VALUES"
          "(8,'Heidi',4,NULL,45,8,0,'research')") != 0) return 1;
    if (q(db, "EMP9", "INSERT INTO employees VALUES"
          "(9,'Ivan',2,NULL,52,-1,5,'contractor')") != 0) return 1;
    if (q(db, "EMP10", "INSERT INTO employees VALUES"
          "(10,'Judy',NULL,52000.00,26,1,NULL,'unassigned')") != 0) return 1;
    if (q(db, "EMP11", "INSERT INTO employees VALUES"
          "(11,'Mallory',1,120000.00,55,9,1,'principal')") != 0) return 1;
    if (q(db, "EMP12", "INSERT INTO employees VALUES"
          "(12,'Niaj',3,39000.00,22,-4,7,'intern')") != 0) return 1;
    if (q(db, "EMP13", "INSERT INTO employees VALUES"
          "(13,'Olivia',2,68000.00,40,6,5,'lead')") != 0) return 1;
    if (q(db, "EMP14", "INSERT INTO employees VALUES"
          "(14,'Peggy',4,56000.25,33,3,0,NULL)") != 0) return 1;
    if (q(db, "EMP15", "INSERT INTO employees VALUES"
          "(15,'Sybil',NULL,48000.00,30,0,NULL,NULL)") != 0) return 1;
    if (q(db, "EMP16", "INSERT INTO employees VALUES"
          "(16,'Trent',1,99000.00,38,7,1,'staff')") != 0) return 1;


    q(db, "COUNT1", "SELECT COUNT(*) FROM employees");
    q(db, "COUNT2", "SELECT COUNT(salary) FROM employees");
    q(db, "SUM1",
      "SELECT SUM(salary), MIN(salary), MAX(salary), AVG(salary) "
      "FROM employees");
    q(db, "DISTINCT1",
      "SELECT DISTINCT dept_id FROM employees ORDER BY dept_id");
    q(db, "DISTINCT2",
      "SELECT DISTINCT rating FROM employees WHERE rating < 3 "
      "ORDER BY rating");
    q(db, "WHERE1",
      "SELECT name, salary FROM employees WHERE salary IS NOT NULL "
      "AND salary > 70000 ORDER BY salary DESC, name LIMIT 6");
    q(db, "LIKE1",
      "SELECT name FROM employees WHERE name LIKE '%a%' "
      "OR name LIKE '_e%' ORDER BY name");
    q(db, "BETWEEN1",
      "SELECT name, age FROM employees WHERE age BETWEEN 30 AND 41 "
      "ORDER BY age, name");
    q(db, "IN1",
      "SELECT name, dept_id FROM employees WHERE dept_id IN (1,3) "
      "AND rating >= 0 ORDER BY name");
    q(db, "INNER1",
      "SELECT d.name, COUNT(*), SUM(e.salary), MIN(e.salary), "
      "MAX(e.salary), AVG(e.salary) "
      "FROM employees e INNER JOIN departments d ON e.dept_id = d.id "
      "GROUP BY d.name HAVING COUNT(*) >= 2 ORDER BY d.name");
    q(db, "LEFT1",
      "SELECT d.name, COUNT(e.id), SUM(e.salary) "
      "FROM departments d LEFT JOIN employees e ON e.dept_id = d.id "
      "GROUP BY d.name ORDER BY d.name");
    q(db, "GROUP1",
      "SELECT dept_id, COUNT(*), AVG(age) FROM employees "
      "WHERE dept_id IS NOT NULL GROUP BY dept_id "
      "HAVING COUNT(*) > 2 ORDER BY dept_id");
    q(db, "ORDERLIMIT1",
      "SELECT name, age FROM employees ORDER BY age DESC, name LIMIT 4");
    q(db, "ORDERLIMIT2",
      "SELECT name FROM employees ORDER BY name LIMIT 3");
    q(db, "SUBQ1",
      "SELECT name, salary FROM employees e WHERE salary IS NOT NULL "
      "AND salary > (SELECT AVG(salary) FROM employees x "
      "WHERE x.dept_id = e.dept_id) ORDER BY name");
    q(db, "SUBQ2",
      "SELECT (SELECT name FROM departments WHERE id = 2), "
      "(SELECT MAX(salary) FROM employees), "
      "(SELECT COUNT(*) FROM employees WHERE dept_id IS NULL)");
    q(db, "SUBQ3",
      "SELECT name FROM employees WHERE dept_id IN "
      "(SELECT id FROM departments WHERE budget > 500000) ORDER BY name");
    q(db, "SUMQ1",
      "SELECT COUNT(*) FROM employees WHERE (dept_id = 1 OR dept_id = 2) "
      "AND NOT (age < 30) AND salary BETWEEN 60000 AND 100000");

    q(db, "UPD1",
      "UPDATE employees SET salary = salary * 1.10, notes = 'raised' "
      "WHERE dept_id = 1 AND age >= 30 AND salary IS NOT NULL");
    q(db, "AFTER-UPD1",
      "SELECT name, salary, notes FROM employees WHERE dept_id = 1 "
      "ORDER BY name");
    q(db, "UPD2",
      "UPDATE employees SET rating = -rating, notes = NULL "
      "WHERE (dept_id = 3 OR dept_id = 4) AND rating > 0");
    q(db, "AFTER-UPD2",
      "SELECT name, rating, notes FROM employees "
      "WHERE dept_id IN (3,4) ORDER BY name");

    q(db, "DEL1",
      "DELETE FROM employees WHERE (dept_id = 3 OR dept_id = 4) "
      "AND age < 30");
    q(db, "AFTER-DEL1", "SELECT COUNT(*) FROM employees");
    q(db, "AFTER-DEL2",
      "SELECT name FROM employees WHERE dept_id IN (3,4) ORDER BY name");

    q(db, "BEGIN-ROLLBACK", "BEGIN");
    q(db, "INS-ROLLBACK",
      "INSERT INTO employees VALUES"
      "(90,'Rollback',2,12345.00,77,0,NULL,'temp')");
    q(db, "UPD-ROLLBACK",
      "UPDATE employees SET salary = 1.0 WHERE dept_id = 2");
    q(db, "ROLLBACK", "ROLLBACK");
    q(db, "AFTER-ROLLBACK1",
      "SELECT COUNT(*) FROM employees WHERE id = 90");
    q(db, "AFTER-ROLLBACK2",
      "SELECT COUNT(*), MIN(salary), MAX(salary) FROM employees "
      "WHERE dept_id = 2");

    q(db, "BEGIN-COMMIT", "BEGIN");
    q(db, "INS-COMMIT",
      "INSERT INTO employees VALUES"
      "(91,'Commit',2,55555.55,44,1,5,'committed')");
    q(db, "UPD-COMMIT",
      "UPDATE employees SET salary = salary + 1000.00 "
      "WHERE id = 91");
    q(db, "COMMIT", "COMMIT");
    q(db, "AFTER-COMMIT1",
      "SELECT id, name, salary, notes FROM employees WHERE id = 91");
    q(db, "AFTER-COMMIT2", "SELECT COUNT(*) FROM employees");

    q(db, "JOIN-3WAY",
      "SELECT d.name, e.name, e.salary "
      "FROM employees e JOIN departments d ON e.dept_id = d.id "
      "LEFT JOIN employees m ON e.manager_id = m.id "
      "WHERE e.salary IS NOT NULL AND e.salary > 60000 "
      "ORDER BY d.name, e.name LIMIT 8");
    q(db, "HAVING2",
      "SELECT dept_id, MIN(age), MAX(age) FROM employees "
      "WHERE dept_id IS NOT NULL GROUP BY dept_id "
      "HAVING MIN(age) < 30 AND MAX(age) > 40 ORDER BY dept_id");
    q(db, "COMPLEX1",
      "SELECT name FROM employees "
      "WHERE (rating BETWEEN -2 AND 2) "
      "AND (notes LIKE '%e%' OR notes IS NULL) "
      "AND dept_id IS NOT NULL ORDER BY name");

    rc = sqlite3_close(db);
    out("CLOSE rc=%d\n", rc);
    out("DONE\n");
    out("__MINICC_END__\n");
    return 0;
}


