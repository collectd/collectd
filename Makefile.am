ACLOCAL_AMFLAGS = -I m4
AM_YFLAGS = -d

if BUILD_WIN32
cpkgdatadir=$(datadir)
cpkglibdir=$(libdir)/plugins
cpkglocalstatedir=${localstatedir}
else
cpkgdatadir=$(pkgdatadir)
cpkglibdir=$(pkglibdir)
cpkglocalstatedir=${localstatedir}/lib/${PACKAGE_NAME}
endif

BUILT_SOURCES = \
	src/libcollectdclient/collectd/lcc_features.h \
	src/liboconfig/parser.h \
	$(dist_man_MANS)


CLEANFILES = \
	.perl-directory-stamp \
	bindings/buildperl/Collectd.pm \
	bindings/buildperl/Collectd/Plugins/OpenVZ.pm \
	bindings/buildperl/Collectd/Unixsock.pm \
	bindings/buildperl/Makefile.PL \
	collectd-api.jar \
	collectd.grpc.pb.cc \
	collectd.grpc.pb.h \
	collectd.pb.cc \
	collectd.pb.h \
	generic-jmx.jar \
	org/collectd/api/*.class \
	org/collectd/java/*.class \
	src/pinba.pb-c.c \
	src/pinba.pb-c.h \
	types.grpc.pb.cc \
	types.grpc.pb.h \
	types.pb.cc \
	types.pb.h


EXTRA_DIST = \
	bindings/perl/Makefile.PL \
	bindings/perl/lib/Collectd.pm \
	bindings/perl/lib/Collectd/Plugins/Monitorus.pm \
	bindings/perl/lib/Collectd/Plugins/OpenVZ.pm \
	bindings/perl/lib/Collectd/Unixsock.pm \
	bindings/perl/uninstall_mod.pl \
	contrib \
	docker \
	opentelemetry-proto/LICENSE \
	opentelemetry-proto/opentelemetry/proto/collector/metrics/v1/metrics_service.proto \
	opentelemetry-proto/opentelemetry/proto/common/v1/common.proto \
	opentelemetry-proto/opentelemetry/proto/metrics/v1/metrics.proto \
	opentelemetry-proto/opentelemetry/proto/resource/v1/resource.proto \
	proto/collectd.proto \
	proto/types.proto \
	README.md \
	src/collectd-email.pod \
	src/collectd-exec.pod \
	src/collectd-java.pod \
	src/collectd-lua.pod \
	src/collectd-nagios.pod \
	src/collectd-perl.pod \
	src/collectd-python.pod \
	src/collectd-snmp.pod \
	src/collectd-tg.pod \
	src/collectd-threshold.pod \
	src/collectd-unixsock.pod \
	src/collectd.conf.pod \
	src/collectd.pod \
	src/collectdctl.pod \
	src/collectdmon.pod \
	src/pinba.proto \
	src/postgresql_default.conf \
	src/types.db \
	src/types.db.pod \
	src/valgrind.FreeBSD.suppress \
	src/valgrind.suppress \
	testwrapper.sh \
	version-gen.sh


dist_man_MANS = \
	src/collectd.1 \
	src/collectd.conf.5 \
	src/collectd-email.5 \
	src/collectd-exec.5 \
	src/collectdctl.1 \
	src/collectd-java.5 \
	src/collectd-lua.5 \
	src/collectdmon.1 \
	src/collectd-nagios.1 \
	src/collectd-perl.5 \
	src/collectd-python.5 \
	src/collectd-snmp.5 \
	src/collectd-tg.1 \
	src/collectd-threshold.5 \
	src/collectd-unixsock.5 \
	src/types.db.5


nodist_pkgconfig_DATA = \
	src/libcollectdclient/libcollectdclient.pc

pkginclude_HEADERS = \
	src/libcollectdclient/collectd/client.h \
	src/libcollectdclient/collectd/lcc_features.h \
	src/libcollectdclient/collectd/network_buffer.h \
	src/libcollectdclient/collectd/network.h \
	src/libcollectdclient/collectd/network_parse.h \
	src/libcollectdclient/collectd/server.h \
	src/libcollectdclient/collectd/types.h

lib_LTLIBRARIES = libcollectdclient.la

if BUILD_WIN32
# TODO: Build all executables on Windows as well.
sbin_PROGRAMS = \
        collectd

bin_PROGRAMS =
else
sbin_PROGRAMS = \
	collectd \
	collectdmon


bin_PROGRAMS = \
	collectd-nagios \
	collectd-tg \
	collectdctl
endif # BUILD_WIN32


noinst_LTLIBRARIES = \
	libavltree.la \
	libcmds.la \
	libcommon.la \
	libformat_graphite.la \
	libformat_influxdb.la \
	libheap.la \
	libignorelist.la \
	libjson_writer.la \
	liblatency.la \
	libllist.la \
	liblookup.la \
	libmetadata.la \
	libmetric.la \
	libmount.la \
	liboconfig.la \
	libresource_metrics.la \
	libstrbuf.la \
	libstrset.la \
	libutf8.la


check_LTLIBRARIES = \
	libplugin_mock.la


check_PROGRAMS = \
	test_common \
	test_format_graphite \
	test_meta_data \
	test_metric \
	test_daemon_cache \
	test_daemon_configfile \
	test_utils_avltree \
	test_utils_cmds \
	test_utils_heap \
	test_utils_json_writer \
	test_utils_latency \
	test_utils_message_parser \
	test_utils_mount \
	test_utils_resource_metrics \
	test_utils_strbuf \
	test_utils_strset \
	test_utils_subst \
	test_utils_time \
	test_utils_vl_lookup \
	test_libcollectd_network_parse \
	test_utils_config_cores


TESTS = $(check_PROGRAMS)

LOG_COMPILER = env VALGRIND="@VALGRIND@" $(abs_srcdir)/testwrapper.sh


jardir = $(cpkgdatadir)/java

pkglib_LTLIBRARIES =


PLUGIN_LDFLAGS = \
	-module \
	-avoid-version \
	-export-symbols-regex '\<module_register\>'
if BUILD_WIN32
PLUGIN_LDFLAGS += -shared -no-undefined -lcollectd -L.
endif


AM_CPPFLAGS = \
	-I$(top_srcdir)/src -I$(top_srcdir)/src/daemon \
	-DPREFIX='"${prefix}"' \
	-DCONFIGFILE='"${sysconfdir}/${PACKAGE_NAME}.conf"' \
	-DLOCALSTATEDIR='"${localstatedir}"' \
	-DPKGLOCALSTATEDIR='"${cpkglocalstatedir}"' \
	-DPLUGINDIR='"${cpkglibdir}"' \
	-DPKGDATADIR='"${cpkgdatadir}"'
if BUILD_WIN32
AM_CPPFLAGS += -DNOGDI
endif

COMMON_DEPS =
if BUILD_WIN32
COMMON_DEPS += collectd.exe
endif

# Link to these libraries..
COMMON_LIBS = $(PTHREAD_LIBS)
if BUILD_WIN32
COMMON_LIBS += -lws2_32
endif
if BUILD_WITH_GNULIB
COMMON_LIBS += -lgnu
endif
if BUILD_WITH_CAPABILITY
COMMON_LIBS += -lcap
endif
if BUILD_WITH_LIBRT
COMMON_LIBS += -lrt
endif
if BUILD_WITH_LIBPOSIX4
COMMON_LIBS += -lposix4
endif
if BUILD_WITH_LIBSOCKET
COMMON_LIBS += -lsocket
endif
if BUILD_WITH_LIBKSTAT
COMMON_LIBS += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
COMMON_LIBS += -ldevinfo
endif


collectd_SOURCES = \
	src/daemon/cmd.h \
	src/daemon/collectd.c \
	src/daemon/collectd.h \
	src/daemon/configfile.c \
	src/daemon/configfile.h \
	src/daemon/data_set.c \
	src/daemon/data_set.h \
	src/daemon/filter_chain.c \
	src/daemon/filter_chain.h \
	src/daemon/globals.c \
	src/daemon/globals.h \
	src/daemon/plugin.c \
	src/daemon/plugin.h \
	src/daemon/resource.c \
	src/daemon/resource.h \
	src/daemon/types_list.c \
	src/daemon/types_list.h \
	src/daemon/unit.c \
	src/daemon/unit.h \
	src/daemon/utils_cache.c \
	src/daemon/utils_cache.h \
	src/daemon/utils_complain.c \
	src/daemon/utils_complain.h \
	src/daemon/utils_random.c \
	src/daemon/utils_random.h \
	src/daemon/utils_subst.c \
	src/daemon/utils_subst.h \
	src/daemon/utils_threshold.c \
	src/daemon/utils_threshold.h \
	src/daemon/utils_time.c \
	src/daemon/utils_time.h \
	src/utils/value_list/value_list.c \
	src/utils/value_list/value_list.h

collectd_CFLAGS = $(AM_CFLAGS)
collectd_CPPFLAGS = $(AM_CPPFLAGS)
collectd_LDFLAGS = -export-dynamic
collectd_LDADD = \
	libavltree.la \
	libcommon.la \
	libheap.la \
	libllist.la \
	libmetadata.la \
	libmetric.la \
	liboconfig.la \
	-lm \
	$(COMMON_LIBS) \
	$(DLOPEN_LIBS)

if BUILD_WIN32
collectd_SOURCES += src/daemon/cmd_windows.c
collectd_LDFLAGS += -ldl -Wl,--out-implib,libcollectd.a
else
collectd_SOURCES += src/daemon/cmd.c
endif

if BUILD_FEATURE_DAEMON
collectd_CPPFLAGS += -DPIDFILE='"${runstatedir}/${PACKAGE_NAME}.pid"'
endif

# The daemon needs to call sg_init, so we need to link it against libstatgrab,
# too. -octo
if BUILD_WITH_LIBSTATGRAB
collectd_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
collectd_LDADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif

if BUILD_WIN32
collectd_LDFLAGS += -Wl,--out-implib,libcollectd.a
endif

collectdmon_SOURCES = src/collectdmon.c


collectd_nagios_SOURCES = src/collectd-nagios.c
collectd_nagios_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient
collectd_nagios_LDADD = libcollectdclient.la
if BUILD_WITH_LIBSOCKET
collectd_nagios_LDADD += -lsocket
endif
if BUILD_AIX
collectd_nagios_LDADD += -lm
endif


collectdctl_SOURCES = src/collectdctl.c
collectdctl_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient
collectdctl_LDADD = libcollectdclient.la
if BUILD_WITH_LIBSOCKET
collectdctl_LDADD += -lsocket
endif
if BUILD_AIX
collectdctl_LDADD += -lm
endif


collectd_tg_SOURCES = src/collectd-tg.c
collectd_tg_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient
collectd_tg_LDADD = \
	$(PTHREAD_LIBS) \
	libheap.la \
	libcollectdclient.la
if BUILD_WITH_LIBSOCKET
collectd_tg_LDADD += -lsocket
endif
if BUILD_WITH_LIBRT
collectd_tg_LDADD += -lrt
endif
if BUILD_AIX
collectd_tg_LDADD += -lm
endif


test_daemon_cache_SOURCES = src/daemon/utils_cache_test.c
test_daemon_cache_LDADD = libplugin_mock.la

test_daemon_configfile_SOURCES = src/daemon/configfile_test.c
test_daemon_configfile_LDADD = libplugin_mock.la

test_common_SOURCES = \
	src/utils/common/common_test.c \
	src/testing.h
test_common_LDADD = libplugin_mock.la

test_meta_data_SOURCES = \
	src/utils/metadata/meta_data_test.c \
	src/testing.h
test_meta_data_LDADD = libplugin_mock.la

test_metric_SOURCES = \
	src/daemon/metric_test.c \
	src/testing.h
test_metric_LDADD = libplugin_mock.la

test_utils_avltree_SOURCES = \
	src/utils/avltree/avltree_test.c \
	src/testing.h
test_utils_avltree_LDADD = libavltree.la $(COMMON_LIBS)

test_utils_heap_SOURCES = \
	src/utils/heap/heap_test.c \
	src/testing.h
test_utils_heap_LDADD = libheap.la $(COMMON_LIBS)

test_utils_message_parser_SOURCES = \
	src/utils/message_parser/message_parser_test.c \
	src/testing.h \
	src/utils_tail_match.c src/utils_tail_match.h \
	src/utils/tail/tail.c src/utils/tail/tail.h \
	src/utils/match/match.c src/utils/match/match.h \
	src/utils/latency/latency.c src/utils/latency/latency.h \
	src/utils/latency/latency_config.c src/utils/latency/latency_config.h
test_utils_message_parser_CPPFLAGS = $(AM_CPPFLAGS)
test_utils_message_parser_LDADD = libplugin_mock.la -lm

test_utils_time_SOURCES = \
	src/daemon/utils_time_test.c \
	src/testing.h
test_utils_time_LDADD = libplugin_mock.la

test_utils_subst_SOURCES = \
	src/daemon/utils_subst_test.c \
	src/testing.h \
	src/daemon/utils_subst.c \
	src/daemon/utils_subst.h
test_utils_subst_LDADD = libplugin_mock.la

test_utils_config_cores_SOURCES = \
	src/utils/config_cores/config_cores_test.c \
	src/testing.h
test_utils_config_cores_LDADD = libplugin_mock.la

libavltree_la_SOURCES = \
	src/utils/avltree/avltree.c \
	src/utils/avltree/avltree.h

libcommon_la_SOURCES = \
	src/utils/common/common.c \
	src/utils/common/common.h
libcommon_la_LIBADD = libmetric.la libstrbuf.la -lm $(COMMON_LIBS)

libheap_la_SOURCES = \
	src/utils/heap/heap.c \
	src/utils/heap/heap.h

libignorelist_la_SOURCES = \
	src/utils/ignorelist/ignorelist.c \
	src/utils/ignorelist/ignorelist.h

libllist_la_SOURCES = \
	src/daemon/utils_llist.c \
	src/daemon/utils_llist.h

libmetadata_la_SOURCES = \
	src/utils/metadata/meta_data.c \
	src/utils/metadata/meta_data.h

libmetric_la_SOURCES = \
		       src/daemon/metric.c \
		       src/daemon/metric.h
libmetric_la_LIBADD = libmetadata.la libutf8.la $(COMMON_LIBS)

libplugin_mock_la_SOURCES = \
	src/daemon/plugin_mock.c \
	src/daemon/plugin_mock.h \
	src/daemon/configfile.c \
	src/daemon/configfile.h \
	src/daemon/globals.c \
	src/daemon/globals.h \
	src/daemon/resource.c \
	src/daemon/resource.h \
	src/daemon/types_list.c \
	src/daemon/types_list.h \
	src/daemon/utils_cache.c \
	src/daemon/utils_cache.h \
	src/daemon/utils_complain.c \
	src/daemon/utils_complain.h \
	src/daemon/utils_time.c \
	src/daemon/utils_time.h \
	src/utils/value_list/value_list.c \
	src/utils/value_list/value_list.h
libplugin_mock_la_CPPFLAGS = $(AM_CPPFLAGS) -DMOCK_TIME
libplugin_mock_la_LIBADD = libavltree.la libmetric.la liboconfig.la libcommon.la libignorelist.la $(COMMON_LIBS)

test_value_list_SOURCES = \
	src/utils/value_list/value_list_test.c \
	src/testing.h
test_value_list_LDADD = libplugin_mock.la
check_PROGRAMS += test_value_list

libformat_graphite_la_SOURCES = \
	src/utils/format_graphite/format_graphite.c \
	src/utils/format_graphite/format_graphite.h
libformat_graphite_la_LIBADD = $(COMMON_LIBS)

test_format_graphite_SOURCES = \
	src/utils/format_graphite/format_graphite_test.c \
	src/testing.h
test_format_graphite_LDADD = \
	libformat_graphite.la \
	libplugin_mock.la \
	libstrbuf.la \
	-lm

libformat_influxdb_la_SOURCES = \
	src/utils/format_influxdb/format_influxdb.c \
	src/utils/format_influxdb/format_influxdb.h

if BUILD_PLUGIN_OPEN_TELEMETRY
noinst_LTLIBRARIES += libformat_open_telemetry.la
libformat_open_telemetry_la_SOURCES = \
	src/utils/format_open_telemetry/format_open_telemetry.cc \
	src/utils/format_open_telemetry/format_open_telemetry.h \
	src/utils/resource_metrics/resource_metrics.c \
	src/utils/resource_metrics/resource_metrics.h \
	opentelemetry/proto/collector/metrics/v1/metrics_service.pb.cc \
	opentelemetry/proto/collector/metrics/v1/metrics_service.pb.h \
	opentelemetry/proto/common/v1/common.pb.cc \
	opentelemetry/proto/common/v1/common.pb.h \
	opentelemetry/proto/metrics/v1/metrics.pb.cc \
	opentelemetry/proto/metrics/v1/metrics.pb.h \
	opentelemetry/proto/resource/v1/resource.pb.cc \
	opentelemetry/proto/resource/v1/resource.pb.h
libformat_open_telemetry_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPROTOBUF_CPPFLAGS)
libformat_open_telemetry_la_LDFLAGS = $(AM_LDFLAGS) $(BUILD_WITH_LIBPROTOBUF_LDFLAGS)
libformat_open_telemetry_la_LIBADD = $(BUILD_WITH_LIBPROTOBUF_LIBS)
endif

noinst_LTLIBRARIES += libformat_json.la
libformat_json_la_SOURCES = \
	src/utils/format_json/format_json.c \
	src/utils/format_json/format_json.h \
	src/utils/format_json/open_telemetry.c \
	src/utils/resource_metrics/resource_metrics.c \
	src/utils/resource_metrics/resource_metrics.h
libformat_json_la_LIBADD = libjson_writer.la libmetric.la

check_PROGRAMS += test_format_json

test_format_json_SOURCES = \
	src/utils/format_json/format_json_test.c \
	src/testing.h
test_format_json_LDADD = \
	libformat_json.la \
	libplugin_mock.la \
	-lm

check_PROGRAMS += test_format_kairosdb
test_format_kairosdb_SOURCES = \
	src/utils/format_kairosdb/format_kairosdb.c \
	src/utils/format_kairosdb/format_kairosdb.h \
	src/utils/format_kairosdb/format_kairosdb_test.c \
	src/testing.h
test_format_kairosdb_LDADD = \
	libjson_writer.la \
	libplugin_mock.la \
	-lm

if BUILD_PLUGIN_CEPH
test_plugin_ceph_SOURCES = src/ceph_test.c
test_plugin_ceph_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_plugin_ceph_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_plugin_ceph_LDADD = libplugin_mock.la $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_plugin_ceph
endif

liblatency_la_SOURCES = \
	src/utils/latency/latency.c \
	src/utils/latency/latency.h \
	src/utils/latency/latency_config.c \
	src/utils/latency/latency_config.h
liblatency_la_LIBADD = \
	libcommon.la \
	-lm

test_utils_latency_SOURCES = \
	src/utils/latency/latency_test.c \
	src/testing.h
test_utils_latency_LDADD = \
	liblatency.la \
	libplugin_mock.la \
	-lm

libcmds_la_SOURCES = \
	src/utils/cmds/cmds.c \
	src/utils/cmds/cmds.h \
	src/utils/cmds/flush.c \
	src/utils/cmds/flush.h \
	src/utils/cmds/getthreshold.c \
	src/utils/cmds/getthreshold.h \
	src/utils/cmds/getval.c \
	src/utils/cmds/getval.h \
	src/utils/cmds/listval.c \
	src/utils/cmds/listval.h \
	src/utils/cmds/putmetric.c \
	src/utils/cmds/putmetric.h \
	src/utils/cmds/putnotif.c \
	src/utils/cmds/putnotif.h \
	src/utils/cmds/putval.c \
	src/utils/cmds/putval.h \
	src/utils/cmds/parse_option.c \
	src/utils/cmds/parse_option.h
libcmds_la_LIBADD = libstrset.la -lm

test_utils_cmds_SOURCES = \
	src/utils/cmds/cmds_test.c \
	src/testing.h
test_utils_cmds_LDADD = \
	libcmds.la \
	libplugin_mock.la

liblookup_la_SOURCES = \
	src/utils/lookup/vl_lookup.c \
	src/utils/lookup/vl_lookup.h
liblookup_la_LIBADD = libavltree.la

test_utils_vl_lookup_SOURCES = \
	src/utils/lookup/vl_lookup_test.c \
	src/testing.h
test_utils_vl_lookup_LDADD = \
	liblookup.la \
	libplugin_mock.la
if BUILD_WITH_LIBKSTAT
test_utils_vl_lookup_LDADD += -lkstat
endif

libmount_la_SOURCES = \
	src/utils/mount/mount.c \
	src/utils/mount/mount.h

test_utils_mount_SOURCES = \
	src/utils/mount/mount_test.c \
	src/testing.h
test_utils_mount_LDADD = \
	libmount.la \
	libplugin_mock.la
if BUILD_WITH_LIBKSTAT
test_utils_mount_LDADD += -lkstat
endif

libresource_metrics_la_SOURCES = src/utils/resource_metrics/resource_metrics.c \
				 src/utils/resource_metrics/resource_metrics.h
libresource_metrics_la_LIBADD = libcommon.la

test_utils_resource_metrics_SOURCES = \
	src/utils/resource_metrics/resource_metrics_test.c \
	src/testing.h
test_utils_resource_metrics_LDADD = libresource_metrics.la libplugin_mock.la

libjson_writer_la_SOURCES = \
	src/utils/json/json_writer.c \
	src/utils/json/json_writer.h

test_utils_json_writer_SOURCES = \
	src/utils/json/json_writer_test.c \
	src/testing.h
test_utils_json_writer_LDADD = libjson_writer.la -lm

if BUILD_WITH_LIBJSON_C
noinst_LTLIBRARIES += libjson_parser.la
libjson_parser_la_SOURCES = \
	src/utils/json/json_parser.c \
	src/utils/json/json_parser.h
libjson_parser_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBJSON_C_CFLAGS)
libjson_parser_la_LIBADD = $(BUILD_WITH_LIBJSON_C_LIBS)

check_PROGRAMS += test_utils_json_parser
test_utils_json_parser_SOURCES = \
	src/utils/json/json_parser_test.c \
	src/testing.h
test_utils_json_parser_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBJSON_C_CFLAGS)
test_utils_json_parser_LDADD = libjson_parser.la libplugin_mock.la
endif

libstrbuf_la_SOURCES = \
		       src/utils/strbuf/strbuf.c \
		       src/utils/strbuf/strbuf.h

test_utils_strbuf_SOURCES = \
			    src/utils/strbuf/strbuf_test.c \
			    src/testing.h
test_utils_strbuf_LDADD = libstrbuf.la

libstrset_la_SOURCES = \
		       src/utils/strset/strset.c \
		       src/utils/strset/strset.h

test_utils_strset_SOURCES = \
			    src/utils/strset/strset_test.c \
			    src/testing.h
test_utils_strset_LDADD = libstrset.la

libcollectdclient_la_SOURCES = \
	src/libcollectdclient/client.c \
	src/libcollectdclient/network.c \
	src/libcollectdclient/network_buffer.c \
	src/libcollectdclient/network_parse.c \
	src/libcollectdclient/server.c \
	src/libcollectdclient/collectd/stdendian.h
libcollectdclient_la_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient \
	-I$(srcdir)/src/daemon
libcollectdclient_la_LDFLAGS = -version-info 3:0:2
libcollectdclient_la_LIBADD = -lm
if BUILD_WIN32
libcollectdclient_la_LDFLAGS += -shared -no-undefined
libcollectdclient_la_LIBADD += -lgnu -lws2_32 -liphlpapi
endif
if BUILD_WITH_LIBGCRYPT
libcollectdclient_la_CPPFLAGS += $(GCRYPT_CFLAGS)
libcollectdclient_la_LIBADD += $(GCRYPT_LIBS)
endif

if !BUILD_WIN32
check_PROGRAMS += test_libcollectd_client
test_libcollectd_client_SOURCES = src/libcollectdclient/client_test.c
test_libcollectd_client_CPPFLAGS = $(libcollectdclient_la_CPPFLAGS)
endif

# network_parse_test.c includes network_parse.c, so no need to link with
# libcollectdclient.so. network_buffer.c is built in for the round trip test.
test_libcollectd_network_parse_SOURCES = \
	src/libcollectdclient/network_parse_test.c \
	src/libcollectdclient/network_buffer.c
test_libcollectd_network_parse_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient
if BUILD_WITH_LIBGCRYPT
test_libcollectd_network_parse_CPPFLAGS += $(GCRYPT_CFLAGS)
test_libcollectd_network_parse_LDADD = $(GCRYPT_LIBS)
endif

if BUILD_FUZZERS
noinst_PROGRAMS = \
	fuzz_libcollectd_network_parse \
	fuzz_utils_cmds

fuzz_libcollectd_network_parse_SOURCES = src/libcollectdclient/network_parse_fuzz.c
fuzz_libcollectd_network_parse_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	-I$(srcdir)/src/libcollectdclient \
	-I$(top_builddir)/src/libcollectdclient
fuzz_libcollectd_network_parse_LDFLAGS = $(LIB_FUZZING_ENGINE)
fuzz_libcollectd_network_parse_LDADD = libcollectdclient.la

fuzz_utils_cmds_SOURCES = src/utils/cmds/cmds_fuzz.c
fuzz_utils_cmds_LDFLAGS = $(LIB_FUZZING_ENGINE)
fuzz_utils_cmds_LDADD = libcmds.la libplugin_mock.la
endif

liboconfig_la_SOURCES = \
	src/liboconfig/oconfig.c \
	src/liboconfig/oconfig.h \
	src/liboconfig/aux_types.h \
	src/liboconfig/scanner.l \
	src/liboconfig/parser.y
liboconfig_la_CPPFLAGS = -I$(srcdir)/src/liboconfig $(AM_CPPFLAGS)
liboconfig_la_LDFLAGS = -avoid-version $(LEXLIB)

libutf8_la_SOURCES = src/utils/utf8/utf8.c src/utils/utf8/utf8.h
check_PROGRAMS += test_utils_utf8
TESTS += test_utils_utf8
test_utils_utf8_SOURCES = src/utils/utf8/utf8_test.c
test_utils_utf8_LDADD = libutf8.la

if BUILD_WITH_LIBCURL
if BUILD_WITH_LIBSSL
if BUILD_WITH_LIBYAJL2
noinst_LTLIBRARIES += liboauth.la
liboauth_la_SOURCES = \
	src/utils/oauth/oauth.c \
	src/utils/oauth/oauth.h
liboauth_la_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	$(BUILD_WITH_LIBCURL_CFLAGS) \
	$(BUILD_WITH_LIBSSL_CFLAGS) \
	$(BUILD_WITH_LIBYAJL_CPPFLAGS)
liboauth_la_LIBADD = \
	$(BUILD_WITH_LIBCURL_LIBS) \
	$(BUILD_WITH_LIBSSL_LIBS) \
	$(BUILD_WITH_LIBYAJL_LIBS)

check_PROGRAMS += test_utils_oauth
TESTS += test_utils_oauth
test_utils_oauth_SOURCES = \
	src/utils/oauth/oauth_test.c
test_utils_oauth_LDADD = \
	liboauth.la \
	libplugin_mock.la

noinst_LTLIBRARIES += libgce.la
libgce_la_SOURCES = \
	src/utils/gce/gce.c \
	src/utils/gce/gce.h
libgce_la_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	$(BUILD_WITH_LIBCURL_CFLAGS)
libgce_la_LIBADD = \
	$(BUILD_WITH_LIBCURL_LIBS)
endif
endif
endif

noinst_LTLIBRARIES += libformat_stackdriver.la
libformat_stackdriver_la_SOURCES = \
	src/utils/format_stackdriver/format_stackdriver.c \
	src/utils/format_stackdriver/format_stackdriver.h
libformat_stackdriver_la_LIBADD = \
	libavltree.la \
	libjson_writer.la \
	$(BUILD_WITH_LIBSSL_LIBS)

check_PROGRAMS += test_format_stackdriver
TESTS += test_format_stackdriver
test_format_stackdriver_SOURCES = \
	src/utils/format_stackdriver/format_stackdriver_test.c \
	src/testing.h
test_format_stackdriver_LDADD = \
	libformat_stackdriver.la \
	libplugin_mock.la \
	-lm

if BUILD_PLUGIN_AGGREGATION
pkglib_LTLIBRARIES += aggregation.la
aggregation_la_SOURCES = \
	src/aggregation.c \
	src/utils/lookup/vl_lookup.c \
	src/utils/lookup/vl_lookup.h
aggregation_la_LDFLAGS = $(PLUGIN_LDFLAGS)
aggregation_la_LIBADD = -lm
endif

if BUILD_PLUGIN_AMQP
pkglib_LTLIBRARIES += amqp.la
amqp_la_SOURCES = src/amqp.c
amqp_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBRABBITMQ_CPPFLAGS)
amqp_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBRABBITMQ_LDFLAGS)
amqp_la_LIBADD = \
	$(BUILD_WITH_LIBRABBITMQ_LIBS) \
	libcmds.la \
	libformat_graphite.la \
	libformat_json.la
endif

if BUILD_PLUGIN_AMQP1
pkglib_LTLIBRARIES += amqp1.la
amqp1_la_SOURCES = \
	src/amqp1.c \
	src/utils/deq/deq.h
amqp1_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBQPIDPROTON_CPPFLAGS)
amqp1_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBQPIDPROTON_LDFLAGS)
amqp1_la_LIBADD = \
	$(BUILD_WITH_LIBQPIDPROTON_LIBS) \
	libcmds.la \
	libformat_graphite.la \
	libformat_json.la
endif

if BUILD_PLUGIN_APACHE
pkglib_LTLIBRARIES += apache.la
apache_la_SOURCES = src/apache.c
apache_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
apache_la_LDFLAGS = $(PLUGIN_LDFLAGS)
apache_la_LIBADD = $(BUILD_WITH_LIBCURL_LIBS)
endif


if BUILD_PLUGIN_APCUPS
pkglib_LTLIBRARIES += apcups.la
apcups_la_SOURCES = src/apcups.c
apcups_la_LDFLAGS = $(PLUGIN_LDFLAGS)
apcups_la_LIBADD =
if BUILD_WITH_LIBSOCKET
apcups_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_APPLE_SENSORS
pkglib_LTLIBRARIES += apple_sensors.la
apple_sensors_la_SOURCES = src/apple_sensors.c
apple_sensors_la_LDFLAGS = $(PLUGIN_LDFLAGS) -framework IOKit
endif

if BUILD_PLUGIN_AQUAERO
pkglib_LTLIBRARIES += aquaero.la
aquaero_la_SOURCES = src/aquaero.c
aquaero_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBAQUAERO5_CFLAGS)
aquaero_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBAQUAERO5_LDFLAGS)
aquaero_la_LIBADD = -laquaero5
endif

if BUILD_PLUGIN_BAROMETER
pkglib_LTLIBRARIES += barometer.la
barometer_la_SOURCES = src/barometer.c
barometer_la_LDFLAGS = $(PLUGIN_LDFLAGS)
barometer_la_LIBADD = -lm $(BUILD_WITH_LIBI2C_LIBS)
endif

if BUILD_PLUGIN_BATTERY
pkglib_LTLIBRARIES += battery.la
battery_la_SOURCES = \
	src/battery.c \
	src/battery_statefs.c
battery_la_LDFLAGS = $(PLUGIN_LDFLAGS)
if BUILD_WITH_LIBIOKIT
battery_la_LDFLAGS += -framework IOKit
endif
endif

if BUILD_PLUGIN_BIND
pkglib_LTLIBRARIES += bind.la
bind_la_SOURCES = src/bind.c
bind_la_CFLAGS = $(AM_CFLAGS) \
	$(BUILD_WITH_LIBCURL_CFLAGS) $(BUILD_WITH_LIBXML2_CFLAGS)
bind_la_LDFLAGS = $(PLUGIN_LDFLAGS)
bind_la_LIBADD = $(BUILD_WITH_LIBCURL_LIBS) $(BUILD_WITH_LIBXML2_LIBS)
endif

if BUILD_PLUGIN_BUDDYINFO
pkglib_LTLIBRARIES += buddyinfo.la
buddyinfo_la_SOURCES = src/buddyinfo.c
buddyinfo_la_LDFLAGS = $(PLUGIN_LDFLAGS)
buddyinfo_la_LIBADD = libignorelist.la

test_plugin_buddyinfo_SOURCES = src/buddyinfo_test.c
test_plugin_buddyinfo_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_buddyinfo_LDADD = libplugin_mock.la libignorelist.la
check_PROGRAMS += test_plugin_buddyinfo
endif

if BUILD_PLUGIN_CAPABILITIES
pkglib_LTLIBRARIES += capabilities.la
capabilities_la_SOURCES = src/capabilities.c \
                          src/utils/dmi/dmi.c \
                          src/utils/dmi/dmi.h
capabilities_la_CPPFLAGS = $(AM_CPPFLAGS) \
	$(BUILD_WITH_LIBMICROHTTPD_CPPFLAGS) $(BUILD_WITH_LIBJANSSON_CPPFLAGS)
capabilities_la_LDFLAGS = $(PLUGIN_LDFLAGS) \
	$(BUILD_WITH_LIBMICROHTTPD_LDFLAGS) $(BUILD_WITH_LIBJANSSON_LDFLAGS)
capabilities_la_LIBADD = $(BUILD_WITH_LIBMICROHTTPD_LIBS) \
	$(BUILD_WITH_LIBJANSSON_LIBS)

test_plugin_capabilities_SOURCES = \
        src/capabilities_test.c
test_plugin_capabilities_CPPFLAGS = $(AM_CPPFLAGS) \
        $(BUILD_WITH_LIBJANSSON_CPPFLAGS)
test_plugin_capabilities_LDFLAGS = $(PLUGIN_LDFLAGS) \
        $(BUILD_WITH_LIBJANSSON_LDFLAGS)
test_plugin_capabilities_LDADD = libplugin_mock.la \
        $(BUILD_WITH_LIBJANSSON_LIBS)
check_PROGRAMS += test_plugin_capabilities
TESTS += test_plugin_capabilities
endif

if BUILD_PLUGIN_CEPH
pkglib_LTLIBRARIES += ceph.la
ceph_la_SOURCES = src/ceph.c
ceph_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
ceph_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
ceph_la_LIBADD = $(BUILD_WITH_LIBYAJL_LIBS)
endif

if BUILD_PLUGIN_CGROUPS
pkglib_LTLIBRARIES += cgroups.la
cgroups_la_SOURCES = src/cgroups.c
cgroups_la_LDFLAGS = $(PLUGIN_LDFLAGS)
cgroups_la_LIBADD = libignorelist.la libmount.la
endif

if BUILD_PLUGIN_CHRONY
pkglib_LTLIBRARIES += chrony.la
chrony_la_SOURCES = src/chrony.c
chrony_la_LDFLAGS = $(PLUGIN_LDFLAGS)
chrony_la_LIBADD = -lm
endif

if BUILD_PLUGIN_CHECK_UPTIME
pkglib_LTLIBRARIES += check_uptime.la
check_uptime_la_SOURCES = src/check_uptime.c
check_uptime_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_CONNECTIVITY
pkglib_LTLIBRARIES += connectivity.la
connectivity_la_SOURCES = src/connectivity.c
connectivity_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMNL_CFLAGS)
connectivity_la_LDFLAGS = $(PLUGIN_LDFLAGS)
connectivity_la_LIBADD = libignorelist.la libjson_writer.la $(BUILD_WITH_LIBMNL_LIBS)

test_plugin_connectivity_SOURCES = \
	src/connectivity_test.c \
	src/testing.h
test_plugin_connectivity_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMNL_CFLAGS)
test_plugin_connectivity_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_connectivity_LDADD = libplugin_mock.la libignorelist.la libjson_writer.la $(BUILD_WITH_LIBMNL_LIBS)
check_PROGRAMS += test_plugin_connectivity
endif

if BUILD_PLUGIN_CONNTRACK
pkglib_LTLIBRARIES += conntrack.la
conntrack_la_SOURCES = src/conntrack.c
conntrack_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_CONTEXTSWITCH
pkglib_LTLIBRARIES += contextswitch.la
contextswitch_la_SOURCES = src/contextswitch.c
contextswitch_la_LDFLAGS = $(PLUGIN_LDFLAGS)
contextswitch_la_LIBADD =
if BUILD_WITH_PERFSTAT
contextswitch_la_LIBADD += -lperfstat
endif
endif

if BUILD_PLUGIN_CPU
pkglib_LTLIBRARIES += cpu.la
cpu_la_SOURCES = src/cpu.c
cpu_la_CFLAGS = $(AM_CFLAGS)
cpu_la_LDFLAGS = $(PLUGIN_LDFLAGS)
cpu_la_LIBADD =
if BUILD_WITH_LIBKSTAT
cpu_la_LIBADD += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
cpu_la_LIBADD += -ldevinfo
endif
if BUILD_WITH_LIBSTATGRAB
cpu_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
cpu_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
if BUILD_WITH_PERFSTAT
cpu_la_LIBADD += -lperfstat
endif

check_PROGRAMS += test_plugin_cpu
test_plugin_cpu_SOURCES = src/cpu_test.c
test_plugin_cpu_CFLAGS = $(AM_CFLAGS)
test_plugin_cpu_LDADD = libplugin_mock.la
if BUILD_WITH_LIBSTATGRAB
test_plugin_cpu_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
test_plugin_cpu_LDADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
endif

if BUILD_PLUGIN_CPUFREQ
pkglib_LTLIBRARIES += cpufreq.la
cpufreq_la_SOURCES = src/cpufreq.c
cpufreq_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_cpufreq_SOURCES = src/cpufreq_test.c
test_plugin_cpufreq_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_cpufreq_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_cpufreq
TESTS += test_plugin_cpufreq
endif

if BUILD_PLUGIN_CPUSLEEP
pkglib_LTLIBRARIES += cpusleep.la
cpusleep_la_SOURCES = src/cpusleep.c
cpusleep_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_CSV
pkglib_LTLIBRARIES += csv.la
csv_la_SOURCES = src/csv.c
csv_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_CURL
pkglib_LTLIBRARIES += curl.la
curl_la_SOURCES = \
	src/curl.c \
	src/utils/curl_stats/curl_stats.c \
	src/utils/curl_stats/curl_stats.h \
	src/utils/match/match.c \
	src/utils/match/match.h
curl_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
curl_la_LDFLAGS = $(PLUGIN_LDFLAGS)
curl_la_LIBADD = liblatency.la $(BUILD_WITH_LIBCURL_LIBS)
endif

if BUILD_PLUGIN_CURL_JSON
pkglib_LTLIBRARIES += curl_json.la
curl_json_la_SOURCES = \
	src/curl_json.c \
	src/utils/curl_stats/curl_stats.c \
	src/utils/curl_stats/curl_stats.h
curl_json_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
curl_json_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
curl_json_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
curl_json_la_LIBADD = $(BUILD_WITH_LIBCURL_LIBS) $(BUILD_WITH_LIBYAJL_LIBS)

test_plugin_curl_json_SOURCES = src/curl_json_test.c \
				src/utils/curl_stats/curl_stats.c
test_plugin_curl_json_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_plugin_curl_json_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_plugin_curl_json_LDADD = libavltree.la libplugin_mock.la $(BUILD_WITH_LIBCURL_LIBS) $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_plugin_curl_json
endif

if BUILD_PLUGIN_CURL_XML
pkglib_LTLIBRARIES += curl_xml.la
curl_xml_la_SOURCES = \
	src/curl_xml.c \
	src/utils/curl_stats/curl_stats.c \
	src/utils/curl_stats/curl_stats.h
curl_xml_la_CFLAGS = $(AM_CFLAGS) \
		$(BUILD_WITH_LIBCURL_CFLAGS) $(BUILD_WITH_LIBXML2_CFLAGS)
curl_xml_la_LDFLAGS = $(PLUGIN_LDFLAGS)
curl_xml_la_LIBADD = $(BUILD_WITH_LIBCURL_LIBS) $(BUILD_WITH_LIBXML2_LIBS)
endif

if BUILD_PLUGIN_DBI
pkglib_LTLIBRARIES += dbi.la
dbi_la_SOURCES = \
	src/dbi.c \
	src/utils/db_query/db_query.c \
	src/utils/db_query/db_query.h
dbi_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBDBI_CPPFLAGS)
dbi_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBDBI_LDFLAGS)
dbi_la_LIBADD = $(BUILD_WITH_LIBDBI_LIBS)
endif

if BUILD_PLUGIN_DCPMM
pkglib_LTLIBRARIES += dcpmm.la
dcpmm_la_SOURCES = src/dcpmm.c
dcpmm_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBPMWAPI_CPPFLAGS)
dcpmm_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBPMWAPI_LDFLAGS)
dcpmm_la_LIBADD = -lpmwapi
endif

if BUILD_PLUGIN_DF
pkglib_LTLIBRARIES += df.la
df_la_SOURCES = src/df.c
df_la_LDFLAGS = $(PLUGIN_LDFLAGS)
df_la_LIBADD = libignorelist.la libmount.la
endif

if BUILD_PLUGIN_DISK
pkglib_LTLIBRARIES += disk.la
disk_la_SOURCES = src/disk.c
disk_la_CFLAGS = $(AM_CFLAGS)
disk_la_CPPFLAGS = $(AM_CPPFLAGS)
disk_la_LDFLAGS = $(PLUGIN_LDFLAGS)
disk_la_LIBADD = libignorelist.la
if BUILD_WITH_LIBKSTAT
disk_la_LIBADD += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
disk_la_LIBADD += -ldevinfo
endif
if BUILD_WITH_LIBIOKIT
disk_la_LDFLAGS += -framework IOKit
endif
if BUILD_WITH_LIBSTATGRAB
disk_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
disk_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
if BUILD_WITH_LIBUDEV
disk_la_CPPFLAGS += $(BUILD_WITH_LIBUDEV_CPPFLAGS)
disk_la_LDFLAGS += $(BUILD_WITH_LIBUDEV_LDFLAGS)
disk_la_LIBADD += $(BUILD_WITH_LIBUDEV_LIBS)
endif
if BUILD_FREEBSD
disk_la_LIBADD += -ldevstat -lgeom
endif
if BUILD_WITH_PERFSTAT
disk_la_LIBADD += -lperfstat
endif
endif

if BUILD_PLUGIN_DNS
pkglib_LTLIBRARIES += dns.la
dns_la_SOURCES = \
	src/dns.c \
	src/utils/dns/dns.c \
	src/utils/dns/dns.h
dns_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPCAP_CPPFLAGS)
dns_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBPCAP_LDFLAGS)
dns_la_LIBADD = $(BUILD_WITH_LIBPCAP_LIBS)

test_plugin_dns_SOURCES = \
	src/dns_test.c \
	src/utils/dns/dns.c \
	src/utils/dns/dns.h
test_plugin_dns_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPCAP_CPPFLAGS)
test_plugin_dns_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBPCAP_LDFLAGS)
test_plugin_dns_LDADD = libplugin_mock.la $(BUILD_WITH_LIBPCAP_LIBS)
check_PROGRAMS += test_plugin_dns
TESTS += test_plugin_dns

if BUILD_FUZZERS
noinst_PROGRAMS += fuzz_utils_dns
fuzz_utils_dns_SOURCES = \
	src/utils/dns/dns_fuzz.c \
	src/utils/dns/dns.c \
	src/utils/dns/dns.h
fuzz_utils_dns_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPCAP_CPPFLAGS)
fuzz_utils_dns_LDFLAGS = $(LIB_FUZZING_ENGINE) $(BUILD_WITH_LIBPCAP_LDFLAGS)
fuzz_utils_dns_LDADD = libplugin_mock.la $(BUILD_WITH_LIBPCAP_LIBS)
endif
endif

if BUILD_PLUGIN_DPDKEVENTS
pkglib_LTLIBRARIES += dpdkevents.la
dpdkevents_la_SOURCES = src/dpdkevents.c src/utils/dpdk/dpdk.c src/utils/dpdk/dpdk.h
dpdkevents_la_CPPFLAGS = $(AM_CPPFLAGS) $(LIBDPDK_CPPFLAGS)
dpdkevents_la_CFLAGS = $(AM_CFLAGS) $(LIBDPDK_CFLAGS)
dpdkevents_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBDPDK_LDFLAGS)
dpdkevents_la_LIBADD = $(LIBDPDK_LIBS)
endif

if BUILD_PLUGIN_DPDKSTAT
pkglib_LTLIBRARIES += dpdkstat.la
dpdkstat_la_SOURCES = src/dpdkstat.c src/utils/dpdk/dpdk.c src/utils/dpdk/dpdk.h
dpdkstat_la_CPPFLAGS = $(AM_CPPFLAGS) $(LIBDPDK_CPPFLAGS)
dpdkstat_la_CFLAGS = $(AM_CFLAGS) $(LIBDPDK_CFLAGS)
dpdkstat_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBDPDK_LDFLAGS)
dpdkstat_la_LIBADD = $(LIBDPDK_LIBS)
endif
if BUILD_PLUGIN_DPDK_TELEMETRY
pkglib_LTLIBRARIES += dpdk_telemetry.la
dpdk_telemetry_la_SOURCES = src/dpdk_telemetry.c
dpdk_telemetry_la_CFLAGS = $(AM_CFLAGS)
dpdk_telemetry_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBJANSSON_LDFLAGS)
dpdk_telemetry_la_LIBADD = $(BUILD_WITH_LIBJANSSON_LIBS)
endif

if BUILD_PLUGIN_DRBD
pkglib_LTLIBRARIES += drbd.la
drbd_la_SOURCES = src/drbd.c
drbd_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_EMAIL
pkglib_LTLIBRARIES += email.la
email_la_SOURCES = src/email.c
email_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_ENTROPY
pkglib_LTLIBRARIES += entropy.la
entropy_la_SOURCES = src/entropy.c
entropy_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_EXEC
pkglib_LTLIBRARIES += exec.la
exec_la_SOURCES = src/exec.c
exec_la_LDFLAGS = $(PLUGIN_LDFLAGS)
exec_la_LIBADD = libcmds.la
endif

if BUILD_PLUGIN_ETHSTAT
pkglib_LTLIBRARIES += ethstat.la
ethstat_la_SOURCES = src/ethstat.c
ethstat_la_LDFLAGS = $(PLUGIN_LDFLAGS)
ethstat_la_LIBADD = libignorelist.la libstrset.la

test_plugin_ethstat_SOURCES = src/ethstat_test.c
test_plugin_ethstat_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_ethstat_LDADD = libplugin_mock.la libavltree.la libstrset.la
check_PROGRAMS += test_plugin_ethstat
TESTS += test_plugin_ethstat
endif

if BUILD_PLUGIN_FHCOUNT
pkglib_LTLIBRARIES += fhcount.la
fhcount_la_SOURCES = src/fhcount.c
fhcount_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_fhcount_SOURCES = src/fhcount_test.c
test_plugin_fhcount_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_fhcount_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_fhcount
TESTS += test_plugin_fhcount
endif

if BUILD_PLUGIN_FILECOUNT
pkglib_LTLIBRARIES += filecount.la
filecount_la_SOURCES = src/filecount.c
filecount_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_filecount_SOURCES = src/filecount_test.c
test_plugin_filecount_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_filecount_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_filecount
TESTS += test_plugin_filecount
endif

if BUILD_PLUGIN_FSCACHE
pkglib_LTLIBRARIES += fscache.la
fscache_la_SOURCES = src/fscache.c
fscache_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_fscache_SOURCES = src/fscache_test.c
test_plugin_fscache_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_fscache_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_fscache
endif

if BUILD_PLUGIN_GMOND
pkglib_LTLIBRARIES += gmond.la
gmond_la_SOURCES = src/gmond.c
gmond_la_CPPFLAGS = $(AM_CPPFLAGS) $(GANGLIA_CPPFLAGS)
gmond_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(GANGLIA_LDFLAGS)
gmond_la_LIBADD = $(GANGLIA_LIBS)
endif

if BUILD_PLUGIN_GPS
pkglib_LTLIBRARIES += gps.la
gps_la_SOURCES = src/gps.c
gps_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBGPS_CFLAGS)
gps_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBGPS_LDFLAGS)
gps_la_LIBADD = -lpthread $(BUILD_WITH_LIBGPS_LIBS)
endif

if BUILD_PLUGIN_GPU_NVIDIA
pkglib_LTLIBRARIES += gpu_nvidia.la
gpu_nvidia_la_SOURCES = src/gpu_nvidia.c
gpu_nvidia_la_CPPFLAGS = $(AM_CPPFLAGS) $(PLUGIN_CPPFLAGS) $(BUILD_WITH_CUDA_CPPFLAGS)
gpu_nvidia_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_CUDA_LDFLAGS)
gpu_nvidia_la_LIBADD = $(BUILD_WITH_CUDA_LIBS)
endif

if BUILD_PLUGIN_GPU_SYSMAN
pkglib_LTLIBRARIES += gpu_sysman.la
gpu_sysman_la_SOURCES = src/gpu_sysman.c
gpu_sysman_la_CPPFLAGS = $(AM_CPPFLAGS) $(PLUGIN_CPPFLAGS) $(LEVEL_ZERO_CFLAGS)
gpu_sysman_la_LDFLAGS = $(PLUGIN_LDFLAGS)
gpu_sysman_la_LIBADD = $(LEVEL_ZERO_LIBS)

test_plugin_gpu_sysman_SOURCES = src/gpu_sysman_test.c
test_plugin_gpu_sysman_CPPFLAGS = $(AM_CPPFLAGS) $(PLUGIN_CPPFLAGS) $(LEVEL_ZERO_CFLAGS)
test_plugin_gpu_sysman_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_gpu_sysman_LDADD = libcommon.la
check_PROGRAMS += test_plugin_gpu_sysman
TESTS += test_plugin_gpu_sysman
endif

if BUILD_PLUGIN_GRPC
pkglib_LTLIBRARIES += grpc.la
grpc_la_SOURCES = src/grpc.cc
nodist_grpc_la_SOURCES = \
	collectd.grpc.pb.cc \
	collectd.pb.cc \
	types.pb.cc
grpc_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBGRPCPP_CPPFLAGS) $(BUILD_WITH_LIBPROTOBUF_CPPFLAGS)
grpc_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBGRPCPP_LDFLAGS) $(BUILD_WITH_LIBPROTOBUF_LDFLAGS)
grpc_la_LIBADD = $(BUILD_WITH_LIBGRPCPP_LIBS) $(BUILD_WITH_LIBPROTOBUF_LIBS)
endif

if BUILD_PLUGIN_HDDTEMP
pkglib_LTLIBRARIES += hddtemp.la
hddtemp_la_SOURCES = src/hddtemp.c
hddtemp_la_LDFLAGS = $(PLUGIN_LDFLAGS)
hddtemp_la_LIBADD =
if BUILD_WITH_LIBSOCKET
hddtemp_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_HUGEPAGES
pkglib_LTLIBRARIES += hugepages.la
hugepages_la_SOURCES = src/hugepages.c
hugepages_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_hugepages_SOURCES = src/hugepages_test.c
test_plugin_hugepages_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_hugepages_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_hugepages
endif

if BUILD_PLUGIN_INFINIBAND
pkglib_LTLIBRARIES += infiniband.la
infiniband_la_SOURCES = src/infiniband.c
infiniband_la_LDFLAGS = $(PLUGIN_LDFLAGS)
infiniband_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_INTEL_PMU
pkglib_LTLIBRARIES += intel_pmu.la
intel_pmu_la_SOURCES = \
	src/intel_pmu.c \
	src/utils/config_cores/config_cores.h \
	src/utils/config_cores/config_cores.c
intel_pmu_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBJEVENTS_CPPFLAGS)
intel_pmu_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBJEVENTS_LDFLAGS)
intel_pmu_la_LIBADD = $(BUILD_WITH_LIBJEVENTS_LIBS)
endif

if BUILD_PLUGIN_INTEL_RDT
pkglib_LTLIBRARIES += intel_rdt.la
intel_rdt_la_SOURCES = \
	src/intel_rdt.c \
	src/utils/proc_pids/proc_pids.c \
	src/utils/proc_pids/proc_pids.h \
	src/utils/config_cores/config_cores.h \
	src/utils/config_cores/config_cores.c
intel_rdt_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBPQOS_CPPFLAGS)
intel_rdt_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBPQOS_LDFLAGS)
intel_rdt_la_LIBADD = $(BUILD_WITH_LIBPQOS_LIBS)

test_plugin_intel_rdt_SOURCES = \
	src/intel_rdt_test.c \
	src/utils/config_cores/config_cores.c \
	src/utils/proc_pids/proc_pids.c
test_plugin_intel_rdt_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPQOS_CPPFLAGS)
test_plugin_intel_rdt_LDFLAGS = $(AM_LDFLAGS) $(BUILD_WITH_LIBPQOS_LDFLAGS)
test_plugin_intel_rdt_LDADD = libplugin_mock.la $(BUILD_WITH_LIBPQOS_LIBS)
check_PROGRAMS += test_plugin_intel_rdt
TESTS += test_plugin_intel_rdt

test_utils_proc_pids_SOURCES = \
	src/utils/proc_pids/proc_pids_test.c \
	src/testing.h
test_utils_proc_pids_LDADD = libplugin_mock.la
check_PROGRAMS += test_utils_proc_pids
TESTS += test_utils_proc_pids
endif

if BUILD_PLUGIN_INTERFACE
pkglib_LTLIBRARIES += interface.la
interface_la_SOURCES = src/interface.c
interface_la_CFLAGS = $(AM_CFLAGS)
interface_la_LDFLAGS = $(PLUGIN_LDFLAGS)
interface_la_LIBADD = libignorelist.la
if BUILD_WITH_LIBSTATGRAB
interface_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
interface_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
else
if BUILD_WITH_LIBKSTAT
interface_la_LIBADD += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
interface_la_LIBADD += -ldevinfo
endif # BUILD_WITH_LIBDEVINFO
endif # !BUILD_WITH_LIBSTATGRAB
if BUILD_WITH_PERFSTAT
interface_la_LIBADD += -lperfstat
endif
endif # BUILD_PLUGIN_INTERFACE

if BUILD_PLUGIN_IPC
pkglib_LTLIBRARIES += ipc.la
ipc_la_SOURCES = src/ipc.c
ipc_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_IPTABLES
pkglib_LTLIBRARIES += iptables.la
iptables_la_SOURCES = src/iptables.c
iptables_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBIPTC_CPPFLAGS)
iptables_la_LDFLAGS = $(PLUGIN_LDFLAGS)
iptables_la_LIBADD = $(BUILD_WITH_LIBIPTC_LDFLAGS)

test_plugin_iptables_SOURCES = src/iptables_test.c
test_plugin_iptables_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBIPTC_CPPFLAGS)
test_plugin_iptables_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_iptables_LDADD = libplugin_mock.la $(BUILD_WITH_LIBIPTC_LDFLAGS)
check_PROGRAMS += test_plugin_iptables
TESTS += test_plugin_iptables
endif

if BUILD_PLUGIN_IPMI
pkglib_LTLIBRARIES += ipmi.la
ipmi_la_SOURCES = src/ipmi.c
ipmi_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_OPENIPMI_CFLAGS)
ipmi_la_LDFLAGS = $(PLUGIN_LDFLAGS)
ipmi_la_LIBADD = libignorelist.la $(BUILD_WITH_OPENIPMI_LIBS)
endif

if BUILD_PLUGIN_IPSTATS
pkglib_LTLIBRARIES += ipstats.la
ipstats_la_SOURCES = src/ipstats.c
ipstats_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_IPVS
pkglib_LTLIBRARIES += ipvs.la
ipvs_la_SOURCES = src/ipvs.c
ipvs_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_IRQ
pkglib_LTLIBRARIES += irq.la
irq_la_SOURCES = src/irq.c
irq_la_LDFLAGS = $(PLUGIN_LDFLAGS)
irq_la_LIBADD = libignorelist.la

test_plugin_irq_SOURCES = src/irq_test.c
test_plugin_irq_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_irq_LDADD = libplugin_mock.la libignorelist.la
check_PROGRAMS += test_plugin_irq
TESTS += test_plugin_irq
endif

if BUILD_PLUGIN_JAVA
pkglib_LTLIBRARIES += java.la
java_la_SOURCES = src/java.c
java_la_CPPFLAGS = $(AM_CPPFLAGS) $(JAVA_CPPFLAGS)
java_la_CFLAGS = $(AM_CFLAGS) $(JAVA_CFLAGS)
java_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(JAVA_LDFLAGS)
java_la_LIBADD = $(JAVA_LIBS)
endif

if BUILD_PLUGIN_LOAD
pkglib_LTLIBRARIES += load.la
load_la_SOURCES = src/load.c
load_la_CFLAGS = $(AM_CFLAGS)
load_la_LDFLAGS = $(PLUGIN_LDFLAGS)
load_la_LIBADD =
if BUILD_WITH_LIBSTATGRAB
load_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
load_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif # BUILD_WITH_LIBSTATGRAB
if BUILD_WITH_PERFSTAT
load_la_LIBADD += -lperfstat
endif
endif # BUILD_PLUGIN_LOAD

if BUILD_PLUGIN_LOGFILE
pkglib_LTLIBRARIES += logfile.la
logfile_la_SOURCES = src/logfile.c
logfile_la_LDFLAGS = $(PLUGIN_LDFLAGS)
logfile_la_DEPENDENCIES = $(COMMON_DEPS)
endif

if BUILD_PLUGIN_LOGPARSER
pkglib_LTLIBRARIES += logparser.la
logparser_la_SOURCES = src/logparser.c \
	src/utils/message_parser/message_parser.c src/utils/message_parser/message_parser.h \
	src/utils_tail_match.c src/utils_tail_match.h \
	src/utils/tail/tail.c src/utils/tail/tail.h \
	src/utils/match/match.c src/utils/match/match.h \
	src/utils/latency/latency.c src/utils/latency/latency.h \
	src/utils/latency/latency_config.c src/utils/latency/latency_config.h
logparser_la_CPPFLAGS = $(AM_CPPFLAGS)
logparser_la_LDFLAGS = $(PLUGIN_LDFLAGS) -lm

test_plugin_logparser_SOURCES = src/logparser_test.c \
       src/utils/match/match.c src/utils/match/match.h \
       src/utils/message_parser/message_parser.c \
       src/utils_tail_match.c src/utils_tail_match.h \
       src/utils/tail/tail.c src/utils/tail/tail.h
test_plugin_logparser_CPPFLAGS = $(AM_CPPFLAGS)
test_plugin_logparser_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_logparser_LDADD = libplugin_mock.la liblatency.la
check_PROGRAMS += test_plugin_logparser
TESTS += test_plugin_logparser
endif

if BUILD_PLUGIN_LOG_LOGSTASH
pkglib_LTLIBRARIES += log_logstash.la
log_logstash_la_SOURCES = src/log_logstash.c
log_logstash_la_LDFLAGS = $(PLUGIN_LDFLAGS)
log_logstash_la_LIBADD = libjson_writer.la

test_plugin_log_logstash_SOURCES = \
	src/log_logstash_test.c \
	src/testing.h
test_plugin_log_logstash_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_log_logstash_LDADD = libplugin_mock.la libjson_writer.la
check_PROGRAMS += test_plugin_log_logstash
endif

if BUILD_PLUGIN_LPAR
pkglib_LTLIBRARIES += lpar.la
lpar_la_SOURCES = src/lpar.c
lpar_la_LDFLAGS = $(PLUGIN_LDFLAGS)
lpar_la_LIBADD = -lperfstat
endif

if BUILD_PLUGIN_LUA
pkglib_LTLIBRARIES += lua.la
lua_la_SOURCES = \
	src/lua.c \
	src/utils_lua.c \
	src/utils_lua.h
lua_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBLUA_CFLAGS)
lua_la_LDFLAGS = $(PLUGIN_LDFLAGS)
lua_la_LIBADD = $(BUILD_WITH_LIBLUA_LIBS)
endif

if BUILD_PLUGIN_MADWIFI
pkglib_LTLIBRARIES += madwifi.la
madwifi_la_SOURCES = \
	src/madwifi.c \
	src/madwifi.h
madwifi_la_LDFLAGS = $(PLUGIN_LDFLAGS)
madwifi_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_MATCH_EMPTY_COUNTER
pkglib_LTLIBRARIES += match_empty_counter.la
match_empty_counter_la_SOURCES = src/match_empty_counter.c
match_empty_counter_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MATCH_HASHED
pkglib_LTLIBRARIES += match_hashed.la
match_hashed_la_SOURCES = src/match_hashed.c
match_hashed_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MATCH_REGEX
pkglib_LTLIBRARIES += match_regex.la
match_regex_la_SOURCES = src/match_regex.c
match_regex_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MATCH_TIMEDIFF
pkglib_LTLIBRARIES += match_timediff.la
match_timediff_la_SOURCES = src/match_timediff.c
match_timediff_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MATCH_VALUE
pkglib_LTLIBRARIES += match_value.la
match_value_la_SOURCES = src/match_value.c
match_value_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MBMON
pkglib_LTLIBRARIES += mbmon.la
mbmon_la_SOURCES = src/mbmon.c
mbmon_la_LDFLAGS = $(PLUGIN_LDFLAGS)
mbmon_la_LIBADD =
if BUILD_WITH_LIBSOCKET
mbmon_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_MCELOG
pkglib_LTLIBRARIES += mcelog.la
mcelog_la_SOURCES = src/mcelog.c
mcelog_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MD
pkglib_LTLIBRARIES += md.la
md_la_SOURCES = src/md.c
md_la_LDFLAGS = $(PLUGIN_LDFLAGS)
md_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_MDEVENTS
pkglib_LTLIBRARIES += mdevents.la
mdevents_la_SOURCES = src/mdevents.c
mdevents_la_CFLAGS = $(AM_FLAGS)
mdevents_la_LDFLAGS = $(PLUGIN_LDFLAGS)
mdevents_la_LIBADD = libignorelist.la

test_plugin_mdevents_SOURCES = src/mdevents_test.c
test_plugin_mdevents_CFLAGS = $(AM_FLAGS)
test_plugin_mdevents_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_mdevents_LDADD = libplugin_mock.la
check_PROGRAMS += test_plugin_mdevents
TESTS += test_plugin_mdevents
endif

if BUILD_PLUGIN_MEMCACHEC
pkglib_LTLIBRARIES += memcachec.la
memcachec_la_SOURCES = \
	src/memcachec.c \
	src/utils/match/match.c \
	src/utils/match/match.h
memcachec_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBMEMCACHED_CPPFLAGS)
memcachec_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBMEMCACHED_LDFLAGS)
memcachec_la_LIBADD = liblatency.la $(BUILD_WITH_LIBMEMCACHED_LIBS)
endif

if BUILD_PLUGIN_MEMCACHED
pkglib_LTLIBRARIES += memcached.la
memcached_la_SOURCES = src/memcached.c
memcached_la_LDFLAGS = $(PLUGIN_LDFLAGS)
memcached_la_LIBADD =
if BUILD_WITH_LIBSOCKET
memcached_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_MEMORY
pkglib_LTLIBRARIES += memory.la
memory_la_SOURCES = src/memory.c
memory_la_CFLAGS = $(AM_CFLAGS)
memory_la_LDFLAGS = $(PLUGIN_LDFLAGS)
memory_la_LIBADD =
if BUILD_WITH_LIBKSTAT
memory_la_LIBADD += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
memory_la_LIBADD += -ldevinfo
endif
if BUILD_WITH_LIBSTATGRAB
memory_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
memory_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
if BUILD_WITH_PERFSTAT
memory_la_LIBADD += -lperfstat
endif
endif

if BUILD_PLUGIN_MIC
pkglib_LTLIBRARIES += mic.la
mic_la_SOURCES = src/mic.c
mic_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_MIC_CPPFLAGS)
mic_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_MIC_LDFLAGS)
mic_la_LIBADD = libignorelist.la $(BUILD_WITH_MIC_LIBS)
endif

if BUILD_PLUGIN_MODBUS
pkglib_LTLIBRARIES += modbus.la
modbus_la_SOURCES = src/modbus.c
modbus_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMODBUS_CFLAGS)
modbus_la_LDFLAGS = $(PLUGIN_LDFLAGS)
modbus_la_LIBADD = $(BUILD_WITH_LIBMODBUS_LIBS)
endif

if BUILD_PLUGIN_MQTT
pkglib_LTLIBRARIES += mqtt.la
mqtt_la_SOURCES = src/mqtt.c
mqtt_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBMOSQUITTO_CPPFLAGS)
mqtt_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBMOSQUITTO_LDFLAGS)
mqtt_la_LIBADD = $(BUILD_WITH_LIBMOSQUITTO_LIBS)
endif

if BUILD_PLUGIN_MMC
pkglib_LTLIBRARIES += mmc.la
mmc_la_SOURCES = src/mmc.c
mmc_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBUDEV_CPPFLAGS)
mmc_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBUDEV_LDFLAGS)
mmc_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBUDEV_LIBS)
endif

if BUILD_PLUGIN_MULTIMETER
pkglib_LTLIBRARIES += multimeter.la
multimeter_la_SOURCES = src/multimeter.c
multimeter_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_MYSQL
pkglib_LTLIBRARIES += mysql.la
mysql_la_SOURCES = src/mysql.c
mysql_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMYSQL_CFLAGS)
mysql_la_LDFLAGS = $(PLUGIN_LDFLAGS)
mysql_la_LIBADD = $(BUILD_WITH_LIBMYSQL_LIBS)
endif

if BUILD_PLUGIN_NETAPP
pkglib_LTLIBRARIES += netapp.la
netapp_la_SOURCES = src/netapp.c
netapp_la_CPPFLAGS = $(AM_CPPFLAGS) $(LIBNETAPP_CPPFLAGS)
netapp_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBNETAPP_LDFLAGS)
netapp_la_LIBADD = libignorelist.la $(LIBNETAPP_LIBS)
endif

if BUILD_PLUGIN_NETLINK
pkglib_LTLIBRARIES += netlink.la
netlink_la_SOURCES = src/netlink.c
netlink_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMNL_CFLAGS)
netlink_la_LDFLAGS = $(PLUGIN_LDFLAGS)
netlink_la_LIBADD = $(BUILD_WITH_LIBMNL_LIBS)

test_plugin_netlink_SOURCES = src/netlink_test.c
test_plugin_netlink_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMNL_CFLAGS)
test_plugin_netlink_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_netlink_LDADD = \
	libplugin_mock.la \
	$(BUILD_WITH_LIBMNL_LIBS)
check_PROGRAMS += test_plugin_netlink
TESTS += test_plugin_netlink
endif

if BUILD_PLUGIN_NETWORK
pkglib_LTLIBRARIES += network.la
network_la_SOURCES = \
	src/network.c \
	src/network.h \
	src/utils_fbhash.c \
	src/utils_fbhash.h
network_la_CPPFLAGS = $(AM_CPPFLAGS)
network_la_LDFLAGS = $(PLUGIN_LDFLAGS)
network_la_LIBADD =
if BUILD_WITH_LIBSOCKET
network_la_LIBADD += -lsocket
endif
if BUILD_WITH_LIBGCRYPT
network_la_CPPFLAGS += $(GCRYPT_CFLAGS)
network_la_LIBADD += $(GCRYPT_LIBS)
endif

test_plugin_network_SOURCES = \
	src/network_test.c \
	src/utils_fbhash.c
test_plugin_network_CPPFLAGS = $(AM_CPPFLAGS) $(GCRYPT_CFLAGS)
test_plugin_network_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_network_LDADD = \
	libavltree.la \
	libplugin_mock.la \
	$(GCRYPT_LIBS)
if BUILD_WITH_LIBSOCKET
test_plugin_network_LDADD += -lsocket
endif
if BUILD_WITH_LIBNSL
test_plugin_network_LDADD += -lnsl
endif
check_PROGRAMS += test_plugin_network

if BUILD_FUZZERS
noinst_PROGRAMS += fuzz_plugin_network
fuzz_plugin_network_SOURCES = \
	src/network_fuzz.c \
	src/utils_fbhash.c
fuzz_plugin_network_CPPFLAGS = $(AM_CPPFLAGS) $(GCRYPT_CFLAGS)
fuzz_plugin_network_LDFLAGS = $(LIB_FUZZING_ENGINE)
fuzz_plugin_network_LDADD = \
	libavltree.la \
	libplugin_mock.la \
	$(GCRYPT_LIBS)
if BUILD_WITH_LIBSOCKET
fuzz_plugin_network_LDADD += -lsocket
endif
if BUILD_WITH_LIBNSL
fuzz_plugin_network_LDADD += -lnsl
endif
endif
endif

if BUILD_PLUGIN_NFS
pkglib_LTLIBRARIES += nfs.la
nfs_la_SOURCES = src/nfs.c
nfs_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_NGINX
pkglib_LTLIBRARIES += nginx.la
nginx_la_SOURCES = src/nginx.c
nginx_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
nginx_la_LDFLAGS = $(PLUGIN_LDFLAGS)
nginx_la_LIBADD = $(BUILD_WITH_LIBCURL_LIBS)
endif

if BUILD_PLUGIN_NOTIFY_DESKTOP
pkglib_LTLIBRARIES += notify_desktop.la
notify_desktop_la_SOURCES = src/notify_desktop.c
notify_desktop_la_CFLAGS = $(AM_CFLAGS) $(LIBNOTIFY_CFLAGS)
notify_desktop_la_LDFLAGS = $(PLUGIN_LDFLAGS)
notify_desktop_la_LIBADD = $(LIBNOTIFY_LIBS)
endif

if BUILD_PLUGIN_NOTIFY_EMAIL
pkglib_LTLIBRARIES += notify_email.la
notify_email_la_SOURCES = src/notify_email.c
notify_email_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBESMTP_CPPFLAGS)
notify_email_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBESMTP_LDFLAGS)
notify_email_la_LIBADD = libstrset.la $(BUILD_WITH_LIBESMTP_LIBS)
endif

if BUILD_PLUGIN_NOTIFY_NAGIOS
pkglib_LTLIBRARIES += notify_nagios.la
notify_nagios_la_SOURCES = src/notify_nagios.c
notify_nagios_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_notify_nagios_SOURCES = src/notify_nagios_test.c \
	src/daemon/configfile.c src/daemon/types_list.c
test_plugin_notify_nagios_CPPFLAGS = $(AM_CPPFLAGS)
test_plugin_notify_nagios_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_notify_nagios_LDADD = libavltree.la liboconfig.la libplugin_mock.la libmetadata.la
check_PROGRAMS += test_plugin_notify_nagios
TESTS += test_plugin_notify_nagios
endif

if BUILD_PLUGIN_NTPD
pkglib_LTLIBRARIES += ntpd.la
ntpd_la_SOURCES = src/ntpd.c
ntpd_la_LDFLAGS = $(PLUGIN_LDFLAGS)
ntpd_la_LIBADD =
if BUILD_WITH_LIBSOCKET
ntpd_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_NUMA
pkglib_LTLIBRARIES += numa.la
numa_la_SOURCES = src/numa.c
numa_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_NUT
pkglib_LTLIBRARIES += nut.la
nut_la_SOURCES = src/nut.c
nut_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBUPSCLIENT_CFLAGS)
nut_la_LDFLAGS = $(PLUGIN_LDFLAGS)
nut_la_LIBADD = $(BUILD_WITH_LIBUPSCLIENT_LIBS)
endif

if BUILD_PLUGIN_OLSRD
pkglib_LTLIBRARIES += olsrd.la
olsrd_la_SOURCES = src/olsrd.c
olsrd_la_LDFLAGS = $(PLUGIN_LDFLAGS)
olsrd_la_LIBADD =
if BUILD_WITH_LIBSOCKET
olsrd_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_ONEWIRE
pkglib_LTLIBRARIES += onewire.la
onewire_la_SOURCES = src/onewire.c
onewire_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBOWCAPI_CPPFLAGS)
onewire_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBOWCAPI_LDFLAGS)
onewire_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBOWCAPI_LIBS)
endif

if BUILD_PLUGIN_OPENLDAP
pkglib_LTLIBRARIES += openldap.la
openldap_la_SOURCES = src/openldap.c
openldap_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBLDAP_CPPFLAGS)
openldap_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBLDAP_LDFLAGS)
openldap_la_LIBADD = -lldap
endif

if BUILD_PLUGIN_OPENVPN
pkglib_LTLIBRARIES += openvpn.la
openvpn_la_SOURCES = src/openvpn.c
openvpn_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_OPEN_TELEMETRY
pkglib_LTLIBRARIES += open_telemetry.la
open_telemetry_la_SOURCES = \
	src/open_telemetry.cc src/open_telemetry.h \
	src/open_telemetry_exporter.cc \
	src/open_telemetry_receiver.cc \
	opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.cc \
	opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.h
open_telemetry_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBGRPCPP_CPPFLAGS) $(BUILD_WITH_LIBPROTOBUF_CPPFLAGS)
open_telemetry_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBGRPCPP_LDFLAGS) $(BUILD_WITH_LIBPROTOBUF_LDFLAGS)
open_telemetry_la_LIBADD = $(BUILD_WITH_LIBGRPCPP_LIBS) $(BUILD_WITH_LIBPROTOBUF_LIBS) libformat_open_telemetry.la
endif

if BUILD_PLUGIN_ORACLE
pkglib_LTLIBRARIES += oracle.la
oracle_la_SOURCES = \
	src/oracle.c \
	src/utils/db_query/db_query.c \
	src/utils/db_query/db_query.h
oracle_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_ORACLE_CPPFLAGS)
oracle_la_LIBADD = $(BUILD_WITH_ORACLE_LIBS)
oracle_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_OVS_EVENTS
pkglib_LTLIBRARIES += ovs_events.la
ovs_events_la_SOURCES = \
	src/ovs_events.c \
	src/utils/ovs/ovs.c \
	src/utils/ovs/ovs.h
ovs_events_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
ovs_events_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
ovs_events_la_LIBADD = libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)

test_utils_ovs_SOURCES = \
	src/utils/ovs/ovs_test.c \
	src/testing.h
test_utils_ovs_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_utils_ovs_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_utils_ovs_LDADD = libplugin_mock.la libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_utils_ovs

test_plugin_ovs_events_SOURCES = \
	src/ovs_events_test.c \
	src/testing.h
test_plugin_ovs_events_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_plugin_ovs_events_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_plugin_ovs_events_LDADD = libplugin_mock.la libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_plugin_ovs_events
endif

if BUILD_PLUGIN_OVS_STATS
pkglib_LTLIBRARIES += ovs_stats.la
ovs_stats_la_SOURCES = \
	src/ovs_stats.c \
	src/utils/ovs/ovs.c \
	src/utils/ovs/ovs.h
ovs_stats_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
ovs_stats_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
ovs_stats_la_LIBADD = libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)

test_plugin_ovs_stats_SOURCES = \
	src/ovs_stats_test.c \
	src/testing.h
test_plugin_ovs_stats_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_plugin_ovs_stats_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_plugin_ovs_stats_LDADD = libplugin_mock.la libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_plugin_ovs_stats
endif

if BUILD_PLUGIN_PCIE_ERRORS
pkglib_LTLIBRARIES += pcie_errors.la
pcie_errors_la_SOURCES = src/pcie_errors.c
pcie_errors_la_CPPFLAGS = $(AM_CPPFLAGS)
pcie_errors_la_LDFLAGS = $(PLUGIN_LDFLAGS)

test_plugin_pcie_errors_SOURCES = \
	src/pcie_errors_test.c \
	src/daemon/utils_llist.c
test_plugin_pcie_errors_CPPFLAGS = $(AM_CPPFLAGS)
test_plugin_pcie_errors_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_pcie_errors_LDADD = \
	libllist.la \
	libplugin_mock.la
check_PROGRAMS += test_plugin_pcie_errors
TESTS += test_plugin_pcie_errors
endif

if BUILD_PLUGIN_PERL
pkglib_LTLIBRARIES += perl.la
perl_la_SOURCES = src/perl.c
# Despite C99 providing the "bool" type thru stdbool.h, Perl defines its own
# version of that type if HAS_BOOL is not defined... *sigh*
perl_la_CPPFLAGS = $(AM_CPPFLAGS) -DHAS_BOOL=1
# Despite off_t being 64 bit wide on 64 bit platforms, Perl insist on using
# off64_t which is only exposed when _LARGEFILE64_SOURCE is defined... *sigh*
# On older platforms we also need _REENTRANT. _GNU_SOURCE sets both of these.
perl_la_CPPFLAGS += -D_GNU_SOURCE
perl_la_CFLAGS = $(AM_CFLAGS) \
	$(PERL_CFLAGS) \
	-DXS_VERSION=\"$(VERSION)\" -DVERSION=\"$(VERSION)\"
perl_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(PERL_LDFLAGS)
perl_la_LIBADD = $(PERL_LIBS)
endif

if BUILD_PLUGIN_PF
pkglib_LTLIBRARIES += pf.la
pf_la_SOURCES = src/pf.c
pf_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_PINBA
pkglib_LTLIBRARIES += pinba.la
pinba_la_SOURCES = src/pinba.c
nodist_pinba_la_SOURCES = \
	src/pinba.pb-c.c \
	src/pinba.pb-c.h
pinba_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPROTOBUF_C_CPPFLAGS)
pinba_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBPROTOBUF_C_LDFLAGS)
pinba_la_LIBADD = $(BUILD_WITH_LIBPROTOBUF_C_LIBS)
endif

if BUILD_PLUGIN_PING
pkglib_LTLIBRARIES += ping.la
ping_la_SOURCES = src/ping.c
ping_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBOPING_CPPFLAGS)
ping_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBOPING_LDFLAGS)
ping_la_LIBADD = -loping -lm
endif

if BUILD_PLUGIN_POSTGRESQL
pkglib_LTLIBRARIES += postgresql.la
postgresql_la_SOURCES = \
	src/postgresql.c \
	src/utils/db_query/db_query.c \
	src/utils/db_query/db_query.h
postgresql_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBPQ_CPPFLAGS)
postgresql_la_LDFLAGS = $(PLUGIN_LDFLAGS) \
	$(BUILD_WITH_LIBPQ_LDFLAGS)
postgresql_la_LIBADD = $(BUILD_WITH_LIBPQ_LIBS)
endif

if BUILD_PLUGIN_POWERDNS
pkglib_LTLIBRARIES += powerdns.la
powerdns_la_SOURCES = src/powerdns.c
powerdns_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_PYTHON
pkglib_LTLIBRARIES += python.la
python_la_SOURCES = \
	src/python.c \
	src/pyconfig.c \
	src/pyvalues.c \
	src/cpython.h
python_la_CPPFLAGS = $(AM_CPPFLAGS) $(LIBPYTHON_CPPFLAGS)
python_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBPYTHON_LDFLAGS)
endif

if HAVE_LIBMNL
noinst_LTLIBRARIES += libtaskstats.la
libtaskstats_la_SOURCES = \
	src/utils/taskstats/taskstats.c \
	src/utils/taskstats/taskstats.h
libtaskstats_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMNL_CFLAGS)
libtaskstats_la_LIBADD = $(BUILD_WITH_LIBMNL_LIBS)
endif

if BUILD_PLUGIN_PROCESSES
pkglib_LTLIBRARIES += processes.la
processes_la_SOURCES = src/processes.c
processes_la_CPPFLAGS = $(AM_CPPFLAGS)
processes_la_LDFLAGS = $(PLUGIN_LDFLAGS)
processes_la_LIBADD =
if BUILD_WITH_LIBKVM_GETPROCS
processes_la_LIBADD += -lkvm
endif
if HAVE_LIBMNL
processes_la_CPPFLAGS += -DHAVE_LIBTASKSTATS=1
processes_la_LIBADD += libtaskstats.la
endif
endif

if BUILD_PLUGIN_PROCEVENT
pkglib_LTLIBRARIES += procevent.la
procevent_la_SOURCES = src/procevent.c
procevent_la_LDFLAGS = $(PLUGIN_LDFLAGS)
procevent_la_LIBADD = libignorelist.la libjson_writer.la

test_plugin_procevent_SOURCES = \
	src/procevent_test.c \
	src/testing.h
test_plugin_procevent_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_procevent_LDADD = libplugin_mock.la libignorelist.la libjson_writer.la
check_PROGRAMS += test_plugin_procevent
endif

if BUILD_PLUGIN_PROTOCOLS
pkglib_LTLIBRARIES += protocols.la
protocols_la_SOURCES = src/protocols.c
protocols_la_LDFLAGS = $(PLUGIN_LDFLAGS)
protocols_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_REDFISH
pkglib_LTLIBRARIES += redfish.la
redfish_la_SOURCES = src/redfish.c
redfish_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBREDFISH_CPPFLAGS)
redfish_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBREDFISH_LDFLAGS)
redfish_la_LIBADD = libstrset.la $(BUILD_WITH_LIBREDFISH_LIBS) -lredfish

test_plugin_redfish_SOURCES = src/redfish_test.c
test_plugin_redfish_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBREDFISH_CPPFLAGS)
test_plugin_redfish_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBREDFISH_LDFLAGS)
test_plugin_redfish_LDADD = libplugin_mock.la libavltree.la libllist.la libstrset.la \
                            $(BUILD_WITH_LIBREDFISH_LIBS) -lredfish -ljansson
check_PROGRAMS += test_plugin_redfish
TESTS += test_plugin_redfish
endif

if BUILD_PLUGIN_REDIS
pkglib_LTLIBRARIES += redis.la
redis_la_SOURCES = src/redis.c
redis_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBHIREDIS_CPPFLAGS)
redis_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBHIREDIS_LDFLAGS)
redis_la_LIBADD = -lhiredis

test_plugin_redis_SOURCES = src/redis_test.c \
	src/daemon/configfile.c \
	src/daemon/types_list.c
test_plugin_redis_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBHIREDIS_CPPFLAGS)
test_plugin_redis_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBHIREDIS_LDFLAGS)
test_plugin_redis_LDADD = liboconfig.la libplugin_mock.la -lhiredis
check_PROGRAMS += test_plugin_redis
TESTS += test_plugin_redis
endif

if BUILD_PLUGIN_ROUTEROS
pkglib_LTLIBRARIES += routeros.la
routeros_la_SOURCES = src/routeros.c
routeros_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBROUTEROS_CPPFLAGS)
routeros_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBROUTEROS_LDFLAGS)
routeros_la_LIBADD = -lrouteros
endif

if BUILD_PLUGIN_RRDCACHED
pkglib_LTLIBRARIES += rrdcached.la
rrdcached_la_SOURCES = \
	src/rrdcached.c \
	src/utils/rrdcreate/rrdcreate.c \
	src/utils/rrdcreate/rrdcreate.h
rrdcached_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBRRD_CFLAGS)
rrdcached_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBRRD_LDFLAGS)
rrdcached_la_LIBADD = $(BUILD_WITH_LIBRRD_LIBS)
endif

if BUILD_PLUGIN_RRDTOOL
pkglib_LTLIBRARIES += rrdtool.la
rrdtool_la_SOURCES = \
	src/rrdtool.c \
	src/utils/rrdcreate/rrdcreate.c \
	src/utils/rrdcreate/rrdcreate.h
rrdtool_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBRRD_CFLAGS)
rrdtool_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBRRD_LDFLAGS)
rrdtool_la_LIBADD = libstrset.la $(BUILD_WITH_LIBRRD_LIBS)

test_plugin_rrdtool_SOURCES = src/rrdtool_test.c \
			      src/daemon/utils_random.c \
			      src/daemon/utils_random.h \
			      src/utils/rrdcreate/rrdcreate.c \
			      src/utils/rrdcreate/rrdcreate.h
test_plugin_rrdtool_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBRRD_CFLAGS)
test_plugin_rrdtool_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBRRD_LDFLAGS)
test_plugin_rrdtool_LDADD = libplugin_mock.la libstrset.la \
			    $(BUILD_WITH_LIBRRD_LIBS)
check_PROGRAMS += test_plugin_rrdtool
endif

if BUILD_PLUGIN_SENSORS
pkglib_LTLIBRARIES += sensors.la
sensors_la_SOURCES = src/sensors.c
sensors_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBSENSORS_CPPFLAGS)
sensors_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBSENSORS_LDFLAGS)
sensors_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBSENSORS_LIBS)

test_plugin_sensors_SOURCES = src/sensors_test.c
test_plugin_sensors_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBSENSORS_CPPFLAGS)
test_plugin_sensors_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBSENSORS_LDFLAGS)
test_plugin_sensors_LDADD = libplugin_mock.la libignorelist.la $(BUILD_WITH_LIBSENSORS_LIBS)
check_PROGRAMS += test_plugin_sensors
TESTS += test_plugin_sensors
endif

if BUILD_PLUGIN_SERIAL
pkglib_LTLIBRARIES += serial.la
serial_la_SOURCES = src/serial.c
serial_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_SIGROK
pkglib_LTLIBRARIES += sigrok.la
sigrok_la_SOURCES = src/sigrok.c
sigrok_la_CFLAGS = $(AM_CFLAGS) $(LIBSIGROK_CFLAGS)
sigrok_la_LDFLAGS = $(PLUGIN_LDFLAGS)
sigrok_la_LIBADD = $(LIBSIGROK_LIBS)
endif

if BUILD_PLUGIN_SLURM
pkglib_LTLIBRARIES += slurm.la
slurm_la_SOURCES = src/slurm.c
slurm_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBSLURM_CFLAGS)
slurm_la_LDFLAGS = $(PLUGIN_LDFLAGS)
slurm_la_LIBADD = $(BUILD_WITH_LIBSLURM_LIBS)
endif

if BUILD_PLUGIN_SMART
if BUILD_WITH_LIBUDEV
pkglib_LTLIBRARIES += smart.la
smart_la_SOURCES = \
    src/smart.c \
    src/nvme.h \
    src/intel-nvme.h
smart_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBATASMART_CPPFLAGS) $(BUILD_WITH_LIBUDEV_CPPFLAGS)
smart_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBATASMART_LDFLAGS) $(BUILD_WITH_LIBUDEV_LDFLAGS)
smart_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBATASMART_LIBS) $(BUILD_WITH_LIBUDEV_LIBS)

test_plugin_smart_SOURCES = src/smart_test.c
test_plugin_smart_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBATASMART_CPPFLAGS) $(BUILD_WITH_LIBUDEV_CPPFLAGS)
test_plugin_smart_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBATASMART_LDFLAGS) $(BUILD_WITH_LIBUDEV_LDFLAGS)
test_plugin_smart_LDADD = libplugin_mock.la $(BUILD_WITH_LIBATASMART_LIBS) $(BUILD_WITH_LIBUDEV_LIBS)
check_PROGRAMS += test_plugin_smart
TESTS += test_plugin_smart
endif
endif

if BUILD_PLUGIN_SNMP
pkglib_LTLIBRARIES += snmp.la
snmp_la_SOURCES = src/snmp.c
snmp_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBNETSNMP_CPPFLAGS)
snmp_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBNETSNMP_LDFLAGS)
snmp_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBNETSNMP_LIBS)
endif

if BUILD_PLUGIN_SNMP_AGENT
pkglib_LTLIBRARIES += snmp_agent.la
snmp_agent_la_SOURCES = src/snmp_agent.c
snmp_agent_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBNETSNMPAGENT_CPPFLAGS)
snmp_agent_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBNETSNMPAGENT_LDFLAGS)
snmp_agent_la_LIBADD = $(BUILD_WITH_LIBNETSNMPAGENT_LIBS)

test_plugin_snmp_agent_SOURCES = src/snmp_agent_test.c
test_plugin_snmp_agent_CPPFLAGS = $(AM_CPPFLAGS) \
	$(BUILD_WITH_LIBNETSNMPAGENT_CPPFLAGS)
test_plugin_snmp_agent_LDFLAGS = $(PLUGIN_LDFLAGS) \
	$(BUILD_WITH_LIBNETSNMPAGENT_LDFLAGS)
test_plugin_snmp_agent_LDADD = libavltree.la libplugin_mock.la libllist.la \
	$(BUILD_WITH_LIBNETSNMPAGENT_LIBS) $(BUILD_WITH_LIBNETSNMP_LIBS)

check_PROGRAMS += test_plugin_snmp_agent
TESTS += test_plugin_snmp_agent


endif

if BUILD_PLUGIN_STATSD
pkglib_LTLIBRARIES += statsd.la
statsd_la_SOURCES = src/statsd.c
statsd_la_LDFLAGS = $(PLUGIN_LDFLAGS)
statsd_la_LIBADD = liblatency.la libstrset.la
endif

if BUILD_PLUGIN_SWAP
pkglib_LTLIBRARIES += swap.la
swap_la_SOURCES = src/swap.c
swap_la_CFLAGS = $(AM_CFLAGS)
swap_la_LDFLAGS = $(PLUGIN_LDFLAGS)
swap_la_LIBADD =
if BUILD_WITH_LIBKSTAT
swap_la_LIBADD += -lkstat
endif
if BUILD_WITH_LIBDEVINFO
swap_la_LIBADD += -ldevinfo
endif
if BUILD_WITH_LIBKVM_GETSWAPINFO
swap_la_LIBADD += -lkvm
endif
if BUILD_WITH_LIBSTATGRAB
swap_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
swap_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
if BUILD_WITH_PERFSTAT
swap_la_LIBADD += -lperfstat
endif

endif

if BUILD_PLUGIN_SYNPROXY
pkglib_LTLIBRARIES += synproxy.la
synproxy_la_SOURCES = src/synproxy.c
synproxy_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_SYSEVENT
pkglib_LTLIBRARIES += sysevent.la
sysevent_la_SOURCES = src/sysevent.c
sysevent_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
sysevent_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
sysevent_la_LIBADD = libignorelist.la libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)

test_plugin_sysevent_SOURCES = \
	src/sysevent_test.c \
	src/testing.h
test_plugin_sysevent_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBYAJL_CPPFLAGS)
test_plugin_sysevent_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBYAJL_LDFLAGS)
test_plugin_sysevent_LDADD = libplugin_mock.la libignorelist.la libjson_writer.la $(BUILD_WITH_LIBYAJL_LIBS)
check_PROGRAMS += test_plugin_sysevent
endif

if BUILD_PLUGIN_SYSLOG
pkglib_LTLIBRARIES += syslog.la
syslog_la_SOURCES = src/syslog.c
syslog_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TABLE
pkglib_LTLIBRARIES += table.la
table_la_SOURCES = src/table.c
table_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TAIL
pkglib_LTLIBRARIES += tail.la
tail_la_SOURCES = \
	src/tail.c \
	src/utils/match/match.c \
	src/utils/match/match.h \
	src/utils/tail/tail.c \
	src/utils/tail/tail.h \
	src/utils_tail_match.c \
	src/utils_tail_match.h
tail_la_LDFLAGS = $(PLUGIN_LDFLAGS)
tail_la_LIBADD = liblatency.la
endif

if BUILD_PLUGIN_TAIL_CSV
pkglib_LTLIBRARIES += tail_csv.la
tail_csv_la_SOURCES = \
	src/tail_csv.c \
	src/utils/tail/tail.c \
	src/utils/tail/tail.h
tail_csv_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TAPE
pkglib_LTLIBRARIES += tape.la
tape_la_SOURCES = src/tape.c
tape_la_LDFLAGS = $(PLUGIN_LDFLAGS)
tape_la_LIBADD = -lkstat -ldevinfo
endif

if BUILD_PLUGIN_TARGET_NOTIFICATION
pkglib_LTLIBRARIES += target_notification.la
target_notification_la_SOURCES = src/target_notification.c
target_notification_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TARGET_REPLACE
pkglib_LTLIBRARIES += target_replace.la
target_replace_la_SOURCES = src/target_replace.c
target_replace_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TARGET_SCALE
pkglib_LTLIBRARIES += target_scale.la
target_scale_la_SOURCES = src/target_scale.c
target_scale_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TARGET_SET
pkglib_LTLIBRARIES += target_set.la
target_set_la_SOURCES = src/target_set.c
target_set_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TARGET_V5UPGRADE
pkglib_LTLIBRARIES += target_v5upgrade.la
target_v5upgrade_la_SOURCES = src/target_v5upgrade.c
target_v5upgrade_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TCPCONNS
pkglib_LTLIBRARIES += tcpconns.la
tcpconns_la_SOURCES = src/tcpconns.c
tcpconns_la_LDFLAGS = $(PLUGIN_LDFLAGS)
tcpconns_la_LIBADD =
if BUILD_WITH_LIBKVM_NLIST
tcpconns_la_LIBADD += -lkvm
endif

test_plugin_tcpconns_SOURCES = src/tcpconns_test.c
test_plugin_tcpconns_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_tcpconns_LDADD = libplugin_mock.la
if BUILD_WITH_LIBKVM_NLIST
test_plugin_tcpconns_LDADD += -lkvm
endif
check_PROGRAMS += test_plugin_tcpconns
TESTS += test_plugin_tcpconns
endif

if BUILD_PLUGIN_TEAMSPEAK2
pkglib_LTLIBRARIES += teamspeak2.la
teamspeak2_la_SOURCES = src/teamspeak2.c
teamspeak2_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TED
pkglib_LTLIBRARIES += ted.la
ted_la_SOURCES = src/ted.c
ted_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_THERMAL
pkglib_LTLIBRARIES += thermal.la
thermal_la_SOURCES = src/thermal.c
thermal_la_LDFLAGS = $(PLUGIN_LDFLAGS)
thermal_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_THRESHOLD
pkglib_LTLIBRARIES += threshold.la
threshold_la_SOURCES = src/threshold.c
threshold_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_TOKYOTYRANT
pkglib_LTLIBRARIES += tokyotyrant.la
tokyotyrant_la_SOURCES = src/tokyotyrant.c
tokyotyrant_la_CPPFLAGS  = $(AM_CPPFLAGS) $(BUILD_WITH_LIBTOKYOTYRANT_CPPFLAGS)
tokyotyrant_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBTOKYOTYRANT_LDFLAGS)
tokyotyrant_la_LIBADD  = $(BUILD_WITH_LIBTOKYOTYRANT_LIBS)
if BUILD_WITH_LIBSOCKET
tokyotyrant_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_TURBOSTAT
pkglib_LTLIBRARIES += turbostat.la
turbostat_la_SOURCES = \
	src/turbostat.c \
	src/msr-index.h
turbostat_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_UBI
pkglib_LTLIBRARIES += ubi.la
ubi_la_SOURCES = src/ubi.c
ubi_la_LDFLAGS = $(PLUGIN_LDFLAGS)
ubi_la_LIBADD = libignorelist.la
endif

if BUILD_PLUGIN_UNIXSOCK
pkglib_LTLIBRARIES += unixsock.la
unixsock_la_SOURCES = src/unixsock.c
unixsock_la_LDFLAGS = $(PLUGIN_LDFLAGS)
unixsock_la_LIBADD = libcmds.la
endif

if BUILD_PLUGIN_UPTIME
pkglib_LTLIBRARIES += uptime.la
uptime_la_SOURCES = src/uptime.c
uptime_la_CFLAGS = $(AM_CFLAGS)
uptime_la_LDFLAGS = $(PLUGIN_LDFLAGS)
uptime_la_LIBADD =
if BUILD_WITH_LIBKSTAT
uptime_la_LIBADD += -lkstat
endif
if BUILD_WITH_PERFSTAT
uptime_la_LIBADD += -lperfstat
endif
endif

if BUILD_PLUGIN_USERS
pkglib_LTLIBRARIES += users.la
users_la_SOURCES = src/users.c
users_la_CFLAGS = $(AM_CFLAGS)
users_la_LDFLAGS = $(PLUGIN_LDFLAGS)
users_la_LIBADD =
if BUILD_WITH_LIBSTATGRAB
users_la_CFLAGS += $(BUILD_WITH_LIBSTATGRAB_CFLAGS)
users_la_LIBADD += $(BUILD_WITH_LIBSTATGRAB_LDFLAGS)
endif
endif

if BUILD_PLUGIN_UUID
pkglib_LTLIBRARIES += uuid.la
uuid_la_SOURCES = src/uuid.c
uuid_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_VARNISH
pkglib_LTLIBRARIES += varnish.la
varnish_la_SOURCES = src/varnish.c
varnish_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBVARNISH_CFLAGS)
varnish_la_LDFLAGS = $(PLUGIN_LDFLAGS)
varnish_la_LIBADD = $(BUILD_WITH_LIBVARNISH_LIBS)
endif

if BUILD_PLUGIN_VIRT
pkglib_LTLIBRARIES += virt.la
virt_la_SOURCES = src/virt.c
virt_la_CFLAGS = $(AM_CFLAGS) \
	$(BUILD_WITH_LIBVIRT_CFLAGS) $(BUILD_WITH_LIBXML2_CFLAGS)
virt_la_LDFLAGS = $(PLUGIN_LDFLAGS)
virt_la_LIBADD = libignorelist.la $(BUILD_WITH_LIBVIRT_LIBS) $(BUILD_WITH_LIBXML2_LIBS)

test_plugin_virt_SOURCES = src/virt_test.c
test_plugin_virt_CPPFLAGS = $(AM_CPPFLAGS) \
	$(BUILD_WITH_LIBVIRT_CPPFLAGS) $(BUILD_WITH_LIBXML2_CFLAGS)
test_plugin_virt_LDFLAGS = $(PLUGIN_LDFLAGS) \
	$(BUILD_WITH_LIBVIRT_LDFLAGS) $(BUILD_WITH_LIBXML2_LDFLAGS)
test_plugin_virt_LDADD = libplugin_mock.la \
	$(BUILD_WITH_LIBVIRT_LIBS) $(BUILD_WITH_LIBXML2_LIBS)
check_PROGRAMS += test_plugin_virt
TESTS += test_plugin_virt
endif

if BUILD_PLUGIN_VMEM
pkglib_LTLIBRARIES += vmem.la
vmem_la_SOURCES = src/vmem.c
vmem_la_LDFLAGS = $(PLUGIN_LDFLAGS)
vmem_la_LIBADD = libstrset.la

test_plugin_vmem_SOURCES = src/vmem_test.c
test_plugin_vmem_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_vmem_LDADD = libplugin_mock.la libstrset.la
check_PROGRAMS += test_plugin_vmem
TESTS += test_plugin_vmem
endif

if BUILD_PLUGIN_VSERVER
pkglib_LTLIBRARIES += vserver.la
vserver_la_SOURCES = src/vserver.c
vserver_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_WIRELESS
pkglib_LTLIBRARIES += wireless.la
wireless_la_SOURCES = src/wireless.c
wireless_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_WRITE_GRAPHITE
pkglib_LTLIBRARIES += write_graphite.la
write_graphite_la_SOURCES = src/write_graphite.c
write_graphite_la_LDFLAGS = $(PLUGIN_LDFLAGS)
write_graphite_la_LIBADD = libformat_graphite.la libstrbuf.la
endif

if BUILD_PLUGIN_WRITE_HTTP
pkglib_LTLIBRARIES += write_http.la
write_http_la_SOURCES = \
	src/write_http.c \
	src/utils/curl_stats/curl_stats.c \
	src/utils/curl_stats/curl_stats.h \
	src/utils/format_kairosdb/format_kairosdb.c \
	src/utils/format_kairosdb/format_kairosdb.h
write_http_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
write_http_la_LDFLAGS = $(PLUGIN_LDFLAGS)
write_http_la_LIBADD = libcmds.la libformat_json.la libformat_influxdb.la $(BUILD_WITH_LIBCURL_LIBS)

test_plugin_write_http_SOURCES = \
	src/write_http_test.c \
	src/utils/curl_stats/curl_stats.c \
	src/utils/format_kairosdb/format_kairosdb.c \
	src/testing.h
test_plugin_write_http_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
test_plugin_write_http_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_write_http_LDADD = \
	libcmds.la \
	libformat_json.la \
	libformat_influxdb.la \
	libplugin_mock.la \
	$(BUILD_WITH_LIBCURL_LIBS)
check_PROGRAMS += test_plugin_write_http
endif

if BUILD_PLUGIN_WRITE_INFLUXDB_UDP
pkglib_LTLIBRARIES += write_influxdb_udp.la
write_influxdb_udp_la_SOURCES = src/write_influxdb_udp.c
write_influxdb_udp_la_CPPFLAGS = $(AM_CPPFLAGS)
write_influxdb_udp_la_LDFLAGS = $(PLUGIN_LDFLAGS)
write_influxdb_udp_la_LIBADD = libformat_influxdb.la
if BUILD_WITH_LIBSOCKET
write_influxdb_udp_la_LIBADD += -lsocket
endif
endif

if BUILD_PLUGIN_WRITE_KAFKA
pkglib_LTLIBRARIES += write_kafka.la
write_kafka_la_SOURCES = src/write_kafka.c
write_kafka_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBRDKAFKA_CPPFLAGS)
write_kafka_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBRDKAFKA_LDFLAGS)
write_kafka_la_LIBADD = \
	libcmds.la \
	libformat_graphite.la \
	libformat_json.la \
	$(BUILD_WITH_LIBRDKAFKA_LIBS)
endif

if BUILD_PLUGIN_WRITE_LOG
pkglib_LTLIBRARIES += write_log.la
write_log_la_SOURCES = src/write_log.c
write_log_la_LDFLAGS = $(PLUGIN_LDFLAGS)
write_log_la_LIBADD = libformat_graphite.la libformat_json.la
endif

if BUILD_PLUGIN_WRITE_MONGODB
pkglib_LTLIBRARIES += write_mongodb.la
write_mongodb_la_SOURCES = src/write_mongodb.c
write_mongodb_la_CFLAGS = $(AM_CFLAGS) $(BUILD_WITH_LIBMONGOC_CFLAGS)
write_mongodb_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBMONGOC_LDFLAGS)
write_mongodb_la_LIBADD = $(BUILD_WITH_LIBMONGOC_LIBS)
endif

if BUILD_PLUGIN_WRITE_PROMETHEUS
pkglib_LTLIBRARIES += write_prometheus.la
write_prometheus_la_SOURCES = src/write_prometheus.c
write_prometheus_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBMICROHTTPD_CPPFLAGS)
write_prometheus_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBMICROHTTPD_LDFLAGS)
write_prometheus_la_LIBADD = libstrset.la $(BUILD_WITH_LIBMICROHTTPD_LIBS)

test_plugin_write_prometheus_SOURCES = src/write_prometheus_test.c
test_plugin_write_prometheus_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBMICROHTTPD_CPPFLAGS)
test_plugin_write_prometheus_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBMICROHTTPD_LDFLAGS)
test_plugin_write_prometheus_LDADD = libplugin_mock.la libavltree.la libstrset.la \
				     $(BUILD_WITH_LIBMICROHTTPD_LIBS)
check_PROGRAMS += test_plugin_write_prometheus
TESTS += test_plugin_write_prometheus
endif

if BUILD_PLUGIN_WRITE_REDIS
pkglib_LTLIBRARIES += write_redis.la
write_redis_la_SOURCES = src/write_redis.c
write_redis_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBHIREDIS_CPPFLAGS)
write_redis_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(BUILD_WITH_LIBHIREDIS_LDFLAGS)
write_redis_la_LIBADD = libformat_json.la -lhiredis

test_plugin_write_redis_SOURCES = src/write_redis_test.c
test_plugin_write_redis_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBHIREDIS_CPPFLAGS)
test_plugin_write_redis_LDFLAGS = $(AM_LDFLAGS) $(BUILD_WITH_LIBMICROHTTPD_LDFLAGS)
test_plugin_write_redis_LDADD = libformat_json.la libplugin_mock.la -lhiredis
check_PROGRAMS += test_plugin_write_redis
TESTS += test_plugin_write_redis
endif

if BUILD_PLUGIN_WRITE_RIEMANN
pkglib_LTLIBRARIES += write_riemann.la
write_riemann_la_SOURCES = \
	src/write_riemann.c \
	src/write_riemann_threshold.c \
	src/write_riemann_threshold.h
write_riemann_la_CFLAGS = $(AM_CFLAGS) $(LIBRIEMANN_CLIENT_CFLAGS)
write_riemann_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBRIEMANN_CLIENT_LIBS)
endif

if BUILD_PLUGIN_WRITE_SENSU
pkglib_LTLIBRARIES += write_sensu.la
write_sensu_la_SOURCES = src/write_sensu.c
write_sensu_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_WRITE_STACKDRIVER
pkglib_LTLIBRARIES += write_stackdriver.la
write_stackdriver_la_SOURCES = src/write_stackdriver.c
write_stackdriver_la_LDFLAGS = $(PLUGIN_LDFLAGS)
write_stackdriver_la_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
write_stackdriver_la_LIBADD = libformat_stackdriver.la libgce.la liboauth.la \
                     $(BUILD_WITH_LIBCURL_LIBS)

test_plugin_write_stackdriver_SOURCES = \
	src/write_stackdriver_test.c \
	src/testing.h
test_plugin_write_stackdriver_CPPFLAGS = $(AM_CPPFLAGS) $(BUILD_WITH_LIBCURL_CFLAGS)
test_plugin_write_stackdriver_LDFLAGS = $(PLUGIN_LDFLAGS)
test_plugin_write_stackdriver_LDADD = libformat_stackdriver.la libgce.la liboauth.la \
	libplugin_mock.la $(BUILD_WITH_LIBCURL_LIBS)
check_PROGRAMS += test_plugin_write_stackdriver
endif

if BUILD_PLUGIN_WRITE_SYSLOG
pkglib_LTLIBRARIES += write_syslog.la
write_syslog_la_SOURCES = src/write_syslog.c
write_syslog_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_WRITE_TSDB
pkglib_LTLIBRARIES += write_tsdb.la
write_tsdb_la_SOURCES = src/write_tsdb.c
write_tsdb_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_XENCPU
pkglib_LTLIBRARIES += xencpu.la
xencpu_la_SOURCES = src/xencpu.c
xencpu_la_CPPFLAGS = $(AM_CPPFLAGS) $(LIBXENCTL_CPPFLAGS)
xencpu_la_LDFLAGS = $(PLUGIN_LDFLAGS) $(LIBXENCTL_LDFLAGS)
xencpu_la_LIBADD = -lxenctrl
endif

if BUILD_PLUGIN_ZFS_ARC
pkglib_LTLIBRARIES += zfs_arc.la
zfs_arc_la_SOURCES = src/zfs_arc.c
zfs_arc_la_LDFLAGS = $(PLUGIN_LDFLAGS)
if BUILD_FREEBSD
zfs_arc_la_LIBADD = -lm
endif
if BUILD_SOLARIS
zfs_arc_la_LIBADD = -lkstat
endif
endif

if BUILD_PLUGIN_ZOOKEEPER
pkglib_LTLIBRARIES += zookeeper.la
zookeeper_la_SOURCES = src/zookeeper.c
zookeeper_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

if BUILD_PLUGIN_ZONE
pkglib_LTLIBRARIES += zone.la
zone_la_SOURCES = src/zone.c
zone_la_LDFLAGS = $(PLUGIN_LDFLAGS)
endif

AM_V_POD2MAN_C = $(am__v_POD2MAN_C_@AM_V@)
am__v_POD2MAN_C_ = $(am__v_POD2MAN_C_@AM_DEFAULT_V@)
am__v_POD2MAN_C_0 = @echo "  POD2MAN " $@;
am__v_POD2MAN_C_1 =

.pod.1:
	$(AM_V_POD2MAN_C)pod2man --release=$(VERSION) --center=$(PACKAGE) $< $@

.pod.5:
	$(AM_V_POD2MAN_C)pod2man --section=5 --release=$(VERSION) --center=$(PACKAGE) $< $@

V_PROTOC = $(v_protoc_@AM_V@)
v_protoc_ = $(v_protoc_@AM_DEFAULT_V@)
v_protoc_0 = @echo "  PROTOC  " $@;

AM_V_PROTOC_C = $(am__v_PROTOC_C_@AM_V@)
am__v_PROTOC_C_ = $(am__v_PROTOC_C_@AM_DEFAULT_V@)
am__v_PROTOC_C_0 = @echo "  PROTOC-C" $@;
am__v_PROTOC_C_1 =

# Protocol buffer for the "pinba" plugin.
if BUILD_PLUGIN_PINBA
BUILT_SOURCES += src/pinba.pb-c.c src/pinba.pb-c.h

src/pinba.pb-c.c src/pinba.pb-c.h: $(srcdir)/src/pinba.proto
	$(AM_V_PROTOC_C)$(PROTOC_C) -I$(srcdir) --c_out . $(srcdir)/src/pinba.proto
endif

if HAVE_PROTOC3
if HAVE_GRPC_CPP
BUILT_SOURCES += collectd.grpc.pb.cc types.grpc.pb.cc collectd.pb.cc types.pb.cc

collectd.grpc.pb.cc types.grpc.pb.cc: $(srcdir)/proto/collectd.proto $(srcdir)/proto/types.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/proto \
		--grpc_out=$(builddir) --plugin=protoc-gen-grpc=$(GRPC_CPP_PLUGIN) \
	$(srcdir)/proto/collectd.proto $(srcdir)/proto/types.proto

collectd.pb.cc: $(srcdir)/proto/collectd.proto $(srcdir)/proto/types.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/proto --cpp_out=$(builddir) \
	$(srcdir)/proto/collectd.proto $(srcdir)/proto/types.proto

types.pb.cc: $(srcdir)/proto/types.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/proto --cpp_out=$(builddir) \
	$(srcdir)/proto/types.proto
endif
endif

if BUILD_PLUGIN_OPEN_TELEMETRY
BUILT_SOURCES += \
	opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.cc \
	opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.h \
	opentelemetry/proto/collector/metrics/v1/metrics_service.pb.cc \
	opentelemetry/proto/collector/metrics/v1/metrics_service.pb.h \
	opentelemetry/proto/common/v1/common.pb.cc \
	opentelemetry/proto/common/v1/common.pb.h \
	opentelemetry/proto/metrics/v1/metrics.pb.cc \
	opentelemetry/proto/metrics/v1/metrics.pb.h \
	opentelemetry/proto/resource/v1/resource.pb.cc \
	opentelemetry/proto/resource/v1/resource.pb.h

opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.cc opentelemetry/proto/collector/metrics/v1/metrics_service.grpc.pb.h: $(srcdir)/opentelemetry-proto/opentelemetry/proto/collector/metrics/v1/metrics_service.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/opentelemetry-proto --grpc_out=$(builddir) \
		--plugin="protoc-gen-grpc=$(GRPC_CPP_PLUGIN)" $<

opentelemetry/proto/collector/metrics/v1/metrics_service.pb.cc opentelemetry/proto/collector/metrics/v1/metrics_service.pb.h: $(srcdir)/opentelemetry-proto/opentelemetry/proto/collector/metrics/v1/metrics_service.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/opentelemetry-proto --cpp_out=$(builddir) $<

opentelemetry/proto/common/v1/common.pb.cc opentelemetry/proto/common/v1/common.pb.h: $(srcdir)/opentelemetry-proto/opentelemetry/proto/common/v1/common.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/opentelemetry-proto --cpp_out=$(builddir) $<

opentelemetry/proto/metrics/v1/metrics.pb.cc opentelemetry/proto/metrics/v1/metrics.pb.h: $(srcdir)/opentelemetry-proto/opentelemetry/proto/metrics/v1/metrics.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/opentelemetry-proto --cpp_out=$(builddir) $<

opentelemetry/proto/resource/v1/resource.pb.cc opentelemetry/proto/resource/v1/resource.pb.h: $(srcdir)/opentelemetry-proto/opentelemetry/proto/resource/v1/resource.proto
	$(V_PROTOC)$(PROTOC) $(PROTOC_FLAGS) -I$(srcdir)/opentelemetry-proto --cpp_out=$(builddir) $<
endif

install-exec-hook:
	$(mkinstalldirs) $(DESTDIR)$(runstatedir)
	$(mkinstalldirs) $(DESTDIR)$(localstatedir)/lib/$(PACKAGE_NAME)
	$(mkinstalldirs) $(DESTDIR)$(localstatedir)/log
	$(mkinstalldirs) $(DESTDIR)$(sysconfdir)
	if test -e $(DESTDIR)$(sysconfdir)/collectd.conf; \
	then \
		$(INSTALL) -m 0640 $(builddir)/src/collectd.conf $(DESTDIR)$(sysconfdir)/collectd.conf.pkg-orig; \
	else \
		$(INSTALL) -m 0640 $(builddir)/src/collectd.conf $(DESTDIR)$(sysconfdir)/collectd.conf; \
	fi; \
	$(mkinstalldirs) $(DESTDIR)$(cpkgdatadir)
	$(INSTALL) -m 0644 $(srcdir)/src/types.db $(DESTDIR)$(cpkgdatadir)/types.db;
	$(INSTALL) -m 0644 $(srcdir)/src/postgresql_default.conf \
		$(DESTDIR)$(cpkgdatadir)/postgresql_default.conf;

uninstall-hook:
	rm -f $(DESTDIR)$(cpkgdatadir)/types.db;
	rm -f $(DESTDIR)$(sysconfdir)/collectd.conf
	rm -f $(DESTDIR)$(cpkgdatadir)/postgresql_default.conf;

all-local: @PERL_BINDINGS@

install-exec-local:
	[ ! -f buildperl/Makefile ] || ( cd buildperl && $(MAKE) install )

# Perl 'make uninstall' does not work as well as wanted.
# So we do the work here.
uninstall-local:
	@PERL@ -I$(DESTDIR)$(prefix) $(srcdir)/bindings/perl/uninstall_mod.pl Collectd
	find $(DESTDIR)$(prefix) -name "perllocal.pod" -exec rm {} \;

clean-local:
	rm -rf buildperl

perl: buildperl/Makefile
	cd buildperl && $(MAKE)

buildperl/Makefile: .perl-directory-stamp buildperl/Makefile.PL \
	$(top_builddir)/config.status
	@# beautify the output a bit
	@echo 'cd buildperl && @PERL@ Makefile.PL @PERL_BINDINGS_OPTIONS@'
	@cd buildperl && ( if ! @PERL@ Makefile.PL @PERL_BINDINGS_OPTIONS@; then \
			echo ""; \
			echo 'Check whether you have set $$PERL_MM_OPT in your environment and try using ./configure --with-perl-bindings=""'; \
			echo ""; \
		fi )

buildperl/Makefile.PL: .perl-directory-stamp $(top_builddir)/config.status

.perl-directory-stamp:
	if test ! -d buildperl; then \
	  mkdir -p buildperl/Collectd/Plugins; \
	  cp $(srcdir)/bindings/perl/lib/Collectd.pm buildperl/; \
	  cp $(srcdir)/bindings/perl/Makefile.PL buildperl/; \
	  cp $(srcdir)/bindings/perl/lib/Collectd/Unixsock.pm buildperl/Collectd/; \
	  cp $(srcdir)/bindings/perl/lib/Collectd/Plugins/OpenVZ.pm buildperl/Collectd/Plugins/; \
	fi
	touch $@

.PHONY: perl


if BUILD_WITH_JAVA
dist_noinst_JAVA = \
	bindings/java/org/collectd/api/Collectd.java \
	bindings/java/org/collectd/api/CollectdConfigInterface.java \
	bindings/java/org/collectd/api/CollectdFlushInterface.java \
	bindings/java/org/collectd/api/CollectdInitInterface.java \
	bindings/java/org/collectd/api/CollectdLogInterface.java \
	bindings/java/org/collectd/api/CollectdMatchFactoryInterface.java \
	bindings/java/org/collectd/api/CollectdMatchInterface.java \
	bindings/java/org/collectd/api/CollectdNotificationInterface.java \
	bindings/java/org/collectd/api/CollectdReadInterface.java \
	bindings/java/org/collectd/api/CollectdShutdownInterface.java \
	bindings/java/org/collectd/api/CollectdTargetFactoryInterface.java \
	bindings/java/org/collectd/api/CollectdTargetInterface.java \
	bindings/java/org/collectd/api/CollectdWriteInterface.java \
	bindings/java/org/collectd/api/DataSet.java \
	bindings/java/org/collectd/api/DataSource.java \
	bindings/java/org/collectd/api/Notification.java \
	bindings/java/org/collectd/api/OConfigItem.java \
	bindings/java/org/collectd/api/OConfigValue.java \
	bindings/java/org/collectd/api/PluginData.java \
	bindings/java/org/collectd/api/ValueList.java \
	bindings/java/org/collectd/java/GenericJMX.java \
	bindings/java/org/collectd/java/GenericJMXConfConnection.java \
	bindings/java/org/collectd/java/GenericJMXConfMBean.java \
	bindings/java/org/collectd/java/GenericJMXConfValue.java \
	bindings/java/org/collectd/java/JMXMemory.java

collectd-api.jar: $(JAVA_TIMESTAMP_FILE)
	$(JAR) cf $(JARFLAGS) $@ org/collectd/api/*.class

generic-jmx.jar: $(JAVA_TIMESTAMP_FILE)
	$(JAR) cf $(JARFLAGS) $@ org/collectd/java/*.class

jar_DATA = collectd-api.jar generic-jmx.jar
endif
