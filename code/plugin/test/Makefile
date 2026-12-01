CXX = g++
CFLAGS = -std=c++23 -O2 -Wall -Wextra -g
CPPFLAGS += -I..
include ../../../plugins/business.mk

BIN_DIR ?= .
TEST_PROGRAM := $(BIN_DIR)/moduleTest
SMOKE_PROGRAM := $(BIN_DIR)/pluginSmoke
MANAGER_PROGRAM := $(BIN_DIR)/pluginmanagerTest
SERVICES_PROGRAM := $(BIN_DIR)/hostservicesTest
FIXTURE_DIR := $(BIN_DIR)/fixtures
FIXTURE_MODES := valid nullApi badAbi badSize missingCreate missingHandle missingDestroy \
	createFailure nullInstance partialCreateFailure handleFailure oversizedBody \
	ignoredAppendFailure invalidBody ignoredInvalidBody emptyBody binaryBody exactLimit chunkedBody versionTwo \
	invalidResponse
FIXTURE_LIBRARIES := $(addprefix $(FIXTURE_DIR)/,$(addsuffix .so,$(FIXTURE_MODES)))
FIXTURE_LIBRARIES += $(FIXTURE_DIR)/noEntry.so $(FIXTURE_DIR)/business.so
FIXTURE_LIBRARIES += $(FIXTURE_DIR)/blockingHandle.so $(FIXTURE_DIR)/blockingCreate.so
FIXTURE_LIBRARIES += $(FIXTURE_DIR)/hostServices.so
HOST_SOURCES := ../module.cpp ../hostservices.cpp ../../http/httprequest.cpp \
	../../buffer/buffer.cpp ../../log/log.cpp ../../pool/sqlconnpool.cpp
HEADERS := ../module.h ../plugin_api.h requestfixture.h ../../handler/handlerresult.h \
	../../http/httprequest.h ../../http/httpmessage.h \
	../hostservices.h ../hostservices_api.h $(wildcard ../../pool/*.h ../../buffer/*.h ../../log/*.h ../../log/*.hpp)
MYSQL_WRAPS := mysql_server_init mysql_init mysql_real_connect mysql_errno mysql_close \
	mysql_thread_init mysql_thread_end mysql_query mysql_commit mysql_rollback mysql_reset_connection \
	mysql_select_db mysql_more_results mysql_stmt_init mysql_stmt_prepare mysql_stmt_param_count \
	mysql_stmt_field_count mysql_stmt_bind_param mysql_stmt_execute mysql_stmt_errno \
	mysql_stmt_affected_rows mysql_stmt_insert_id mysql_stmt_bind_result mysql_stmt_fetch \
	mysql_stmt_fetch_column mysql_stmt_close
comma := ,

.PHONY: all test clean
.DELETE_ON_ERROR:

all: $(TEST_PROGRAM) $(SMOKE_PROGRAM) $(MANAGER_PROGRAM) $(SERVICES_PROGRAM) $(FIXTURE_LIBRARIES)

$(MANAGER_PROGRAM): pluginmanagerTest.cpp $(HOST_SOURCES) ../pluginmanager.cpp ../pluginreloader.cpp \
		$(HEADERS) ../pluginmanager.h ../pluginreloader.h Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) pluginmanagerTest.cpp $(HOST_SOURCES) ../pluginmanager.cpp \
		../pluginreloader.cpp -o "$@" -pthread -ldl -lmysqlclient

$(TEST_PROGRAM): moduleTest.cpp $(HOST_SOURCES) $(HEADERS) Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) moduleTest.cpp $(HOST_SOURCES) -o "$@" -pthread -ldl -lmysqlclient

$(SMOKE_PROGRAM): pluginSmoke.cpp $(HOST_SOURCES) $(HEADERS) Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) pluginSmoke.cpp $(HOST_SOURCES) -o "$@" -pthread -ldl -lmysqlclient

$(SERVICES_PROGRAM): hostservicesTest.cpp $(HOST_SOURCES) $(HEADERS) Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) hostservicesTest.cpp $(HOST_SOURCES) -o "$@" -pthread -ldl \
		-lmysqlclient $(addprefix -Wl$(comma)--wrap=,$(MYSQL_WRAPS))

$(FIXTURE_DIR)/hostServices.so: hostservicesfixture.cpp ../hostservices_api.h ../plugin_api.h Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -fvisibility=hidden "$<" -o "$@"

$(FIXTURE_DIR)/business.so: $(BUSINESS_SOURCES) $(BUSINESS_HEADERS) $(BUSINESS_MAKEFILE) Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) $(BUSINESS_SO_FLAGS) $(BUSINESS_SOURCES) -o "$@"

$(FIXTURE_DIR)/noEntry.so: fixture.cpp ../plugin_api.h Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -fvisibility=hidden -fno-gnu-unique \
		-DFIXTURE_NO_ENTRY "$<" -o "$@"

$(FIXTURE_DIR)/blockingHandle.so: blockingfixture.cpp ../plugin_api.h Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -fvisibility=hidden -fno-gnu-unique "$<" -o "$@"

$(FIXTURE_DIR)/blockingCreate.so: blockingfixture.cpp ../plugin_api.h Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -fvisibility=hidden -fno-gnu-unique -DBLOCK_CREATE "$<" -o "$@"

$(FIXTURE_DIR)/%.so: fixture.cpp ../plugin_api.h Makefile
	mkdir -p "$(FIXTURE_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -fvisibility=hidden -fno-gnu-unique \
		-DFIXTURE_MODE=FixtureMode::$* "$<" -o "$@"

test: all
	timeout 30s "$(TEST_PROGRAM)" "$(FIXTURE_DIR)"
	timeout 30s "$(MANAGER_PROGRAM)" "$(FIXTURE_DIR)"
	"$(SMOKE_PROGRAM)" "$(FIXTURE_DIR)/business.so"
	@set -e; \
	testCases=$$("$(SERVICES_PROGRAM)" --list); \
	for testCase in $$testCases; do \
		timeout 10s "$(SERVICES_PROGRAM)" "$$testCase" "$(FIXTURE_DIR)/hostServices.so"; \
	done

clean:
	rm -f -- "$(TEST_PROGRAM)" "$(SMOKE_PROGRAM)" "$(MANAGER_PROGRAM)" "$(SERVICES_PROGRAM)" $(FIXTURE_LIBRARIES) "$(FIXTURE_DIR)/lifecycle.log" "$(FIXTURE_DIR)/manager-lifecycle.log"
