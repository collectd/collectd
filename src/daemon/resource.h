/**
 * collectd - src/daemon/resource.c
 * Copyright (C) 2023       Florian octo Forster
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
 **/

#ifndef DAEMON_RESOURCE_H
#define DAEMON_RESOURCE_H 1

#include "collectd.h"
#include "daemon/metric.h"

/* resource_attributes_init selects the default resource attributes depending
 * on "type". Returns ENOENT if type is not known. The defaults are populated
 * by the first call to default_resource_attributes(). */
int resource_attributes_init(char const *type);

/* resource_attribute_update configures a global resource attribute. It is
 * applied on top of the default attributes, overwriting an attribute of the
 * same name. If "value" is NULL or the empty string, the attribute is removed.
 * Must be called before the first call to default_resource_attributes(). */
int resource_attribute_update(char const *key, char const *value);

/* default_resource_attributes returns the global resource attributes. The
 * first call builds them, so it must happen after "hostname_g" has been set. */
label_set_t default_resource_attributes(void);

#endif
