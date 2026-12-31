-- Run in the target database, then configure the writer with
-- Statement "SELECT collectd_insert($1, $2, $3, $4, $5, $6, $7)"
-- StoreRates false
CREATE TABLE collectd_metrics (
    time_stamp timestamptz NOT NULL,
    name text NOT NULL,
    metric_type text NOT NULL,
    unit text,
    resource jsonb NOT NULL,
    labels jsonb NOT NULL,
    value numeric NOT NULL
);

CREATE FUNCTION collectd_insert(timestamptz, text, text, text, jsonb, jsonb, numeric)
RETURNS void LANGUAGE SQL AS $$
    INSERT INTO collectd_metrics (time_stamp, name, metric_type, unit, resource, labels, value)
    VALUES ($1, $2, $3, $4, $5, $6, $7);
$$;
