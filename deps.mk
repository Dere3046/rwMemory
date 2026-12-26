DEPS_LIB_NAME := rwMemory
DEPS_LIB_OBJS := lib/rwmem.o lib/rwmem_req.o lib/rwmem_proc.o \
		 lib/ioremap.o lib/dmabuf.o lib/touch.o lib/ghost.o
DEPS_LIB_INCS := lib
DEPS_LIB_DEPS := Type_info
ifdef RWMEM_STEALTH
DEPS_LIB_OBJS += lib/stealth.o
DEPS_LIB_DEPS += HooKern
endif
ifdef RWMEM_HIDEDIR
DEPS_LIB_OBJS += lib/hide.o
DEPS_LIB_DEPS += hidedir
endif
