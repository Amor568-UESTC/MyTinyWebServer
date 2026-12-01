BUSINESS_MAKEFILE := $(lastword $(MAKEFILE_LIST))
BUSINESS_PLUGIN_DIR := $(dir $(BUSINESS_MAKEFILE))
BUSINESS_CODE_DIR := $(BUSINESS_PLUGIN_DIR)../code
BUSINESS_DIR := $(BUSINESS_CODE_DIR)/business
BUSINESS_MODULE_DIRS := $(BUSINESS_DIR) $(addprefix $(BUSINESS_DIR)/,common page system user)

BUSINESS_SOURCES := $(BUSINESS_PLUGIN_DIR)business.cpp $(wildcard $(addsuffix /*.cpp,$(BUSINESS_MODULE_DIRS))) \
	$(BUSINESS_CODE_DIR)/http/formurlencoded.cpp
BUSINESS_HEADERS := $(wildcard $(addsuffix /*.h,$(BUSINESS_MODULE_DIRS))) \
	$(addprefix $(BUSINESS_CODE_DIR)/http/,formurlencoded.h httpmessage.h) \
	$(addprefix $(BUSINESS_CODE_DIR)/plugin/,plugin_api.h hostservices_api.h)
BUSINESS_SO_FLAGS := -fPIC -shared -fvisibility=hidden -fno-gnu-unique
