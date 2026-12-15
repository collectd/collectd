#!/bin/sh
# Run as an unprivileged user with PostgreSQL tools in PATH and an installed
# collectd with the postgresql and logfile plugins. Pass the binary as $1.
set -eu
collectd=${1:-collectd}
tmp=$(mktemp -d /tmp/collectd-pg.XXXXXXXX)
pid=
cleanup() {
  if [ -n "$pid" ]; then
    kill "$pid" 2>/dev/null || true
    wait "$pid" || true
  fi
  pg_ctl -D "$tmp/data" -m fast stop >/dev/null 2>&1 || true
  rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
unset PGSERVICE PGHOSTADDR
export PGHOST="$tmp" PGPORT=5432 PGDATABASE=postgres PGUSER="$(id -un)"
initdb -D "$tmp/data" -A trust --no-locale -E UTF8 >/dev/null
pg_ctl -D "$tmp/data" -l "$tmp/postgres.log" \
  -o "-k $tmp -p 5432 -c listen_addresses=''" start
psql -X -v ON_ERROR_STOP=1 -f "$(dirname "$0")/collectd_insert_v6.sql"

psql -X -v ON_ERROR_STOP=1 <<'SQL'
CREATE SCHEMA "a|b";
CREATE TABLE "a|b".collectd_metrics (id integer);
SQL

cat >"$tmp/test.conf" <<EOF
Hostname "pg-test"
BaseDir "$tmp"
Interval 1
LoadPlugin logfile
<Plugin logfile>
  File "STDERR"
</Plugin>
LoadPlugin postgresql
<Plugin postgresql>
  <Query sample>
    Statement "SELECT 42.5 AS val, 'a' || chr(34) || 'b' AS tag, 18446744073709551615 AS total, -1.25 AS change, 3.75 AS elapsed"
    <Result>
      Metric "test.gauge"
      Type "gauge"
      Unit "1"
      InstancesFrom "tag"
      ValuesFrom "val"
    </Result>
    <Result>
      Metric "test.counter"
      Type "counter"
      ValuesFrom "total"
    </Result>
    <Result>
      Metric "test.change"
      Type "up_down_fp"
      ValuesFrom "change"
    </Result>
    <Result>
      Metric "test.elapsed"
      Type "counter_fp"
      ValuesFrom "elapsed"
    </Result>
  </Query>
  <Writer raw>
    Statement "SELECT collectd_insert(\$1, \$2, \$3, \$4, \$5, \$6, \$7)"
    StoreRates false
  </Writer>
  <Writer rates>
    Statement "SELECT collectd_insert(\$1, \$2, \$3, \$4, \$5, \$6, \$7)"
    StoreRates true
  </Writer>
  <Database postgres>
    Host "$tmp"
    Instance "integration"
    Plugin "custom"
    Query sample
    Query backends
    Query transactions
    Query queries
    Query queries_by_table
    Query query_plans
    Query query_plans_by_table
    Query table_states
    Query table_states_by_table
    Query disk_io
    Query disk_usage
    Query disk_io_by_table
    Writer raw
    Writer rates
    CommitInterval 1
  </Database>
</Plugin>
EOF
sed 's/ValuesFrom "val"/ValuesFrom "val" "total"/' "$tmp/test.conf" >"$tmp/invalid.conf"
if "$collectd" -t -C "$tmp/invalid.conf" >"$tmp/config.log" 2>&1; then
  echo "A metric with multiple value columns was accepted" >&2
  exit 1
fi
grep -q 'exactly one value column' "$tmp/config.log"
"$collectd" -f -C "$tmp/test.conf" &
pid=$!
for attempt in 1 2 3 4 5 6 7 8 9 10; do
  sleep 1
  kill -0 "$pid"
  if [ "$(psql -XAt -v ON_ERROR_STOP=1 <<'SQL'
SELECT bool_or(name = 'test.gauge' AND value = 42.5 AND unit = '1'
               AND labels->>'tag' = 'a"b' AND labels->>'db.namespace' = 'postgres'
               AND labels->>'db.system.name' = 'postgresql'
               AND labels->>'collectd.plugin.instance' = 'integration'
               AND labels->>'collectd.plugin.name' = 'custom'
               AND resource->>'host.name' = 'pg-test')
   AND bool_or(name = 'test.counter' AND metric_type = 'counter' AND value = 18446744073709551615)
   AND bool_or(name = 'test.counter' AND metric_type = 'gauge' AND value = 0)
   AND bool_or(name = 'test.change' AND metric_type = 'up_down_fp' AND value = -1.25)
   AND bool_or(name = 'test.elapsed' AND metric_type = 'counter_fp' AND value = 3.75)
   AND bool_or(name = 'postgresql.database.size' AND metric_type = 'up_down' AND value > 0)
   AND bool_or(name = 'postgresql.block.operations'
               AND labels->>'db.collection.name' = 'collectd_metrics'
               AND labels->>'db.namespace' = 'postgres'
               AND labels->>'postgresql.schema.name' = 'public'
               AND labels->>'postgresql.block.operation' = 'read'
               AND labels->>'postgresql.block.source' = 'heap')
   AND bool_or(name = 'postgresql.block.operations'
               AND labels->>'db.collection.name' = 'collectd_metrics'
               AND labels->>'db.namespace' = 'postgres'
               AND labels->>'postgresql.schema.name' = 'a|b')
   AND bool_or(name = 'postgresql.transactions' AND labels->>'postgresql.transaction.outcome' = 'commit')
   AND count(DISTINCT name) FILTER (WHERE name LIKE 'postgresql.%') = 9
FROM collectd_metrics;
SQL
)" = t ]; then
    kill "$pid"
    wait "$pid"
    pid=
    echo "PostgreSQL read/write checks passed."
    exit 0
  fi
done
psql -Xc 'SELECT DISTINCT name, metric_type, labels, value FROM collectd_metrics LIMIT 30'
exit 1
