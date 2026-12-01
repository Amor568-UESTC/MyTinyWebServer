CXX = g++
CFLAGS = -std=c++23 -O2 -Wall -Wextra
VERSION ?= v1
BIN_DIR ?= .
TARGET := $(BIN_DIR)/business.$(VERSION).so

include business.mk

.PHONY: all

all: $(TARGET)

$(TARGET): $(BUSINESS_SOURCES) $(BUSINESS_HEADERS) $(BUSINESS_MAKEFILE) Makefile
	mkdir -p "$(BIN_DIR)"
	@set -eu; \
	if [ -e "$@" ]; then \
		printf 'Version already exists: %s. Use a new VERSION.\n' "$@" >&2; \
		exit 1; \
	fi; \
	pluginBuildDir=$$(mktemp -d "$(BIN_DIR)/.business.XXXXXX"); \
	trap 'rm -rf -- "$$pluginBuildDir"' EXIT; \
	$(CXX) $(CPPFLAGS) $(CFLAGS) $(BUSINESS_SO_FLAGS) \
		-DTINYWEB_BUSINESS_VERSION='"$(VERSION)"' $(BUSINESS_SOURCES) -o "$$pluginBuildDir/business.so"; \
	ln -- "$$pluginBuildDir/business.so" "$@"; \
	printf 'Published %s\n' "$@"
