/**
 * collectd - src/daemon/plugin_mock.h
 * Copyright (C) 2026       Florian octo Forster
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Authors:
 *   Florian octo Forster <octo at collectd.org>
 */

#ifndef PLUGIN_MOCK_H
#define PLUGIN_MOCK_H

/* The mock implements the interface declared in plugin.h. This header only
 * declares the additional functions tests use to control the mock. */
#include "plugin.h"

typedef int (*plugin_dispatch_metric_family_cb)(metric_family_t const *);

/* fake_plugin_dispatch_metric_family forwards plugin_dispatch_metric_family()
 * calls to "callback" and returns its result. Passing NULL restores the
 * default behavior of returning ENOTSUP. */
int fake_plugin_dispatch_metric_family(
    plugin_dispatch_metric_family_cb callback);

#endif /* PLUGIN_MOCK_H */
