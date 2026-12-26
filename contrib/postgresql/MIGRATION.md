# Migrating the PostgreSQL plugin from collectd 5 to 6

The plugin requires libpq and YAJL 2. Enabling `--enable-compatibility-mode`
does not restore the collectd 5 configuration syntax or writer arguments.

## Before you start

Save your collectd 5 configuration, including files loaded with `Include`.
Keep a copy of any custom `types.db` entries, query SQL and writer schema.
List the metrics and labels or identifiers used by dashboards and alerts.
Use every row below that applies to your setup.

| In your collectd 5 configuration | What to change |
| --- | --- |
| Any `Database` block | [Check how you identify each database](#database-identity). |
| Predefined queries, including the defaults | [Update dashboards and alerts](#predefined-queries). |
| Custom or copied `Query` blocks | [Rewrite each result](#custom-queries) and check SQL parameters. |
| `Writer` blocks | [Update SQL and check the schema and rate settings](#writers). |

[Test separately](#verify-the-migration) before switching production traffic.
Keep the old binary, configuration and writer schema available for rollback.

## Database identity

Remove `Plugin` and `Instance` from every `Database` block, even if you use
only predefined queries. The plugin warns and ignores these options.
Use `db.system.name` (`postgresql`), `db.namespace` (database name),
`server.address` and `server.port` to select the source. For a Unix socket,
the address is the socket directory.

These labels do not preserve custom aliases. For example, if you used
`Instance "production"` to distinguish two databases named `app`, update
filters to match the correct server and port. Check that each old source
still has a distinct label set before combining results.

## Predefined queries

Keep your `Query` lines and install the collectd 6
[query definitions](../../src/postgresql_default.conf). If you copied or
overrode a definition, follow the [custom query steps](#custom-queries).

All 11 query names from collectd 5.12 are available. The table groups each
database-wide query with its `_by_table` variant, where available. For example,
`queries_by_table` emits the same metric names as `queries` and adds
`postgresql.schema.name` and `db.collection.name` (the table name). If you
collect both, select one scope before summing to avoid counting rows twice.

The instance column shows the prefix before any schema and table names.
Values in each list correspond in order.

| Query | v5 type | v5 instance | v6 metric | v6 label and values |
| --- | --- | --- | --- | --- |
| `backends` | `pg_numbackends` | — | `postgresql.backend.count` | — |
| `transactions` | `pg_xact` | `commit`, `rollback` | `postgresql.transactions` | `postgresql.transaction.outcome` = `commit`, `rollback` |
| `queries` | `pg_n_tup_c` | `ins`, `upd`, `del` | `postgresql.row.operations` | `postgresql.row.operation` = `insert`, `update`, `delete` |
| `queries` | `pg_n_tup_c` | `hot_upd` | `postgresql.row.hot_updates` | — |
| `query_plans` | `pg_scan` | `seq`, `idx` | `postgresql.scans` | `postgresql.scan.type` = `sequential`, `index` |
| `query_plans` | `pg_scan` | `seq_tup_read`, `idx_tup_fetch` | `postgresql.scan.rows` | `postgresql.scan.type` = `sequential`, `index` |
| `table_states` | `pg_n_tup_g` | `live`, `dead` | `postgresql.row.count` | `postgresql.row.state` = `live`, `dead` |
| `disk_io` | `pg_blks` | e.g. `idx_hit` | `postgresql.block.operations` | `postgresql.block.source` = `index`, `postgresql.block.operation` = `hit` |
| `disk_usage` | `pg_db_size` | — | `postgresql.database.size` | — |

For `disk_io`, map `heap`, `idx`, `toast` and `tidx` to `heap`, `index`, `toast`
and `toast_index`. The suffix gives the operation (`read` or `hit`). These
counters count blocks. Database size is in bytes.

## Custom queries

Remove `Param "instance"` and update the SQL, renumbering any remaining
placeholders. Use `Param "database"` only if the query needs the database
name. It cannot supply a custom instance alias.

Remove `PluginInstanceFrom` from the `Query` block. If its column identifies
the source of each row, use `LabelFrom` in each relevant `Result` to keep
that distinction.

Give each SQL result column a unique name. Unlike collectd 5, collectd 6
matches column names case-sensitively. Check that `ValueFrom`, `LabelFrom`
and `MetadataFrom` match the names returned by PostgreSQL exactly. Use
SQL aliases where necessary.

In collectd 5, `Type` names a data set in `types.db`. Look up each data
source and check what its SQL column measures. In collectd 6, choose a
`MetricFamilyName` and a `Type` based on the meaning of the value. Check
the unit and convert values in SQL if necessary, as `Unit` only describes them.

| What the column measures | v6 `Type` | Example |
| --- | --- | --- |
| Cumulative integer | `counter` | Transactions committed |
| Cumulative fractional value | `counter_fp` | Total execution time in seconds |
| Additive integer that can rise or fall | `up_down` | Open connections |
| Additive fractional value that can rise or fall | `up_down_fp` | Allocated CPU cores |
| Value that cannot meaningfully be summed | `gauge` | Cache hit ratio |

For example, this collectd 5 query counts connections by state.

```apache
<Query connections>
  Statement "SELECT coalesce(state, 'unknown') AS status, count(*) AS n \
             FROM pg_stat_activity WHERE datname = $1 GROUP BY 1"
  Param "database"
  <Result>
    Type "gauge"
    InstancesFrom "status"
    ValuesFrom "n"
  </Result>
</Query>
```

In collectd 6, keep the SQL and give the metric a name and a type. The
connection count can rise and fall and can be summed across states, so use
`up_down`. Use `gauge` for non-additive values such as ratios.

```apache
<Query connections>
  Statement "SELECT coalesce(state, 'unknown') AS status, count(*) AS n \
             FROM pg_stat_activity WHERE datname = $1 GROUP BY 1"
  Param "database"
  <Result>
    MetricFamilyName "postgresql.connections"
    Type "up_down"
    Unit "{connection}"
    LabelFrom "status" "postgresql.connection.state"
    ValueFrom "n"
  </Result>
</Query>
```

- Split a multi-column `ValuesFrom` into one `Result` per value column.
  Specify `ValueFrom` in each one. Omitting it selects the first column.
  If columns count the same thing across categories, you can instead return
  one row per category with a label, as in the
  [`transactions` query](../../src/postgresql_default.conf#L24).
- Replace each `InstancesFrom` column with a `LabelFrom`. For a constant
  such as `InstancePrefix "commit"`, select `'commit' AS outcome` in SQL
  and add `LabelFrom "outcome" "postgresql.transaction.outcome"`.
- Without `LabelFrom`, the plugin derives labels from the remaining columns
  after excluding value and metadata columns across all results. It prefixes
  column names with `postgresql.result.` unless they already contain a period.
  Exclude timestamps and other changing fields to avoid creating a new time
  series on every read.
- `MetadataFrom` attaches string metadata to a metric. Metadata does not
  affect metric identity. The PostgreSQL writer does not pass it to SQL.

## Writers

A writer now receives one metric per call. Rewrite the SQL and check the
destination schema. Dropping the last two arguments alone would change
the meaning of every parameter after the timestamp.

| Parameter | collectd 5 | collectd 6 |
| --- | --- | --- |
| `$1` | Timestamp with time zone | Timestamp with time zone |
| `$2` | Host | Metric family name |
| `$3` | Plugin | Metric type after rate conversion |
| `$4` | Plugin instance | Unit or SQL NULL |
| `$5` | Type | Resource attributes (JSON) |
| `$6` | Type instance | Metric labels (JSON) |
| `$7` | Data source names (array) | Numeric value |
| `$8` | Data source types (array) | Removed |
| `$9` | Values (array) | Removed |

To try the [collectd 6 sample schema](collectd_insert_v6.sql), run the SQL
in a test database. It creates a new table and function and leaves historical
data in the [collectd 5 schema](collectd_insert.sql). Add the following block
inside `<Plugin postgresql>` and reference it with `Writer "raw"` in the
destination `Database` block.

```apache
<Writer raw>
  Statement "SELECT collectd_insert($1, $2, $3, $4, $5, $6, $7)"
  StoreRates false
</Writer>
```

Default queries run only when a `Database` block specifies neither `Query`
nor `Writer`. If you add a writer to a block that relies on the defaults,
explicitly list the queries you want to keep running.

`StoreRates false` stores cumulative counters. By default, `StoreRates true`
writes counters as per-second gauges once a rate is available. Check whether
your dashboard already calculates rates before choosing this setting.

## Verify the migration

To test the sample writer, include `Query "transactions"` in the source
`Database` block alongside the other queries you want to test.

1. Run `collectd -t -C /path/to/collectd.conf` with the collectd 6 binary.
   A successful configuration check does not validate SQL execution.
2. Run `collectd -f -C /path/to/collectd.conf` in a test instance. Allow
   at least two read intervals and any configured `CommitInterval`. Check
   the log for warnings and errors. Confirm that each configured query
   produces the expected metrics, labels and units in your output. One
   successful query can hide failures in others.
3. For the sample writer, run the SQL below on the destination, substituting
   the database, address and port of the source.

```sql
SELECT time_stamp, labels->>'db.namespace' AS database_name,
       labels->>'postgresql.transaction.outcome' AS outcome,
       metric_type, unit, value
FROM collectd_metrics
WHERE name = 'postgresql.transactions'
  AND labels->>'db.namespace' = 'app'
  AND labels->>'server.address' = 'db01.example.com'
  AND labels->>'server.port' = '5432'
ORDER BY time_stamp DESC
LIMIT 10;
```

Check for both `commit` and `rollback`. With `StoreRates false`, expect
`counter` and `{transaction}`. Compare the values with `xact_commit` and
`xact_rollback` in the source's `pg_stat_database`, allowing for activity
between samples. With `StoreRates true`, expect `gauge` and `{transaction}/s`.
