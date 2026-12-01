CXX = g++
CFLAGS = -std=c++23 -O2 -Wall -Wextra -g
include ../../../plugins/business.mk

BIN_DIR ?= .
TEST_PROGRAM := $(BIN_DIR)/businessTest
PLUGIN := $(BIN_DIR)/business-test.so

.PHONY: all test clean
.DELETE_ON_ERROR:

all: $(TEST_PROGRAM) $(PLUGIN)

$(TEST_PROGRAM): businessTest.cpp ../../plugin/plugin_api.h ../../plugin/hostservices_api.h Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) "$<" -o "$@" -ldl

$(PLUGIN): $(BUSINESS_SOURCES) $(BUSINESS_HEADERS) $(BUSINESS_MAKEFILE) Makefile
	mkdir -p "$(BIN_DIR)"
	$(CXX) $(CPPFLAGS) $(CFLAGS) $(BUSINESS_SO_FLAGS) \
		-DTINYWEB_BUSINESS_VERSION='"v-test"' $(BUSINESS_SOURCES) -o "$@"

test: all
	timeout 15s "$(TEST_PROGRAM)" "$(BIN_DIR)/business-test.so"

clean:
	rm -f -- "$(TEST_PROGRAM)" "$(PLUGIN)"
