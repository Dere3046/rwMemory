obj-m := rwmem.o

KDIR := $(KDIR)
MDIR := $(realpath $(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ODIR := $(MDIR)/out/$(VER)

# transport mode syscall sock none
RWMEM_TRANSPORT ?= syscall
# optional stealth primitives uxn hwbp ptrace shadow
RWMEM_STEALTH ?= 1
# optional proc hide via KMSDK builtin hidedir
RWMEM_HIDEDIR ?= 1

RWMEM_EXTRA_OBJ :=
HK_NEED_CORE := 0
HK_NEED_INLINE := 0
HK_NEED_KPROBE := 0

ifeq ($(RWMEM_STEALTH),1)
RWMEM_EXTRA_OBJ += lib/stealth.o
ccflags-y += -DCONFIG_RWMEM_STEALTH
HK_NEED_CORE := 1
HK_NEED_INLINE := 1
endif

ifeq ($(RWMEM_HIDEDIR),1)
RWMEM_EXTRA_OBJ += lib/hide.o
ccflags-y += -DCONFIG_RWMEM_HIDEDIR
HK_NEED_CORE := 1
HK_NEED_INLINE := 1
HK_NEED_KPROBE := 1
endif

ifeq ($(RWMEM_TRANSPORT),syscall)
DEPS := KernCall Type_info
RWMEM_TRANS_OBJ := src/rwmem_sc.o
ccflags-y += -DCONFIG_RWMEM_TRANSPORT_SYSCALL
ccflags-y += -DCONFIG_KERNSC_PATCH
ccflags-y += -DCONFIG_KERNSC_DISCOVER
HK_NEED_CORE := 1
else ifeq ($(RWMEM_TRANSPORT),sock)
DEPS := KernCall Type_info
RWMEM_TRANS_OBJ := src/rwmem_sock.o
ccflags-y += -DCONFIG_RWMEM_TRANSPORT_SOCK
else ifeq ($(RWMEM_TRANSPORT),none)
DEPS := Type_info
RWMEM_TRANS_OBJ :=
ifeq ($(HK_NEED_CORE),1)
DEPS += HooKern
endif
else
$(error unknown RWMEM_TRANSPORT=$(RWMEM_TRANSPORT))
endif

ifeq ($(RWMEM_HIDEDIR),1)
DEPS += hidedir
endif

DEPS_OBJS_DROP := \
	deps/Type_info/lib/dwarf.o \
	deps/Type_info/lib/slide.o

ifeq ($(RWMEM_TRANSPORT),syscall)
DEPS_OBJS_DROP += deps/KernCall/lib/sc_sock.o deps/KernCall/lib/sc_slide.o
else ifeq ($(RWMEM_TRANSPORT),sock)
DEPS_OBJS_DROP += deps/KernCall/lib/sc.o deps/KernCall/lib/sc_slide.o
endif

ccflags-y += -DHK_NO_PTR -DHK_NO_SLOT -DHK_NO_SIGHOOK -DHK_NO_SIGNAL
ccflags-y += -DHK_NO_REDIR -DHK_NO_INSPECT -DHK_NO_HOOK -DHK_NO_XREF
ccflags-y += -DHK_NO_CFI -DHK_NO_LSM -DHK_NO_BINDER -DHK_NO_OWN

DEPS_OBJS_DROP += \
	deps/HooKern/lib/hk_ksym.o \
	deps/HooKern/lib/hk_ptr.o \
	deps/HooKern/lib/hk_slot.o \
	deps/HooKern/lib/hk_redir.o \
	deps/HooKern/lib/hk_inspect.o \
	deps/HooKern/lib/hk_hook.o \
	deps/HooKern/lib/hk_sighook.o \
	deps/HooKern/lib/hk_signal.o \
	deps/HooKern/lib/hk_cfi.o \
	deps/HooKern/lib/hk_binder.o \
	deps/HooKern/lib/hk_lsm.o \
	deps/HooKern/lib/hk_xref.o \
	deps/HooKern/lib/hk_own.o

ifneq ($(HK_NEED_CORE),1)
DEPS_OBJS_DROP += \
	deps/HooKern/lib/hk.o \
	deps/HooKern/lib/hk_patch.o \
	deps/HooKern/lib/hk_flush.o
endif

ifneq ($(HK_NEED_INLINE),1)
ccflags-y += -DHK_NO_INLINE
DEPS_OBJS_DROP += \
	deps/HooKern/lib/hk_inline.o \
	deps/HooKern/lib/hk_inline_stub.o
endif

ifneq ($(HK_NEED_KPROBE),1)
ccflags-y += -DHK_NO_KPROBE -DHK_NO_KRETPROBE
DEPS_OBJS_DROP += \
	deps/HooKern/lib/hk_kprobe.o \
	deps/HooKern/lib/hk_kretprobe.o
endif

include $(MDIR)/mk/deps.mk

rwmem-y := src/rwmem_main.o $(RWMEM_TRANS_OBJ) lib/rwmem.o lib/rwmem_req.o \
	lib/rwmem_proc.o lib/ioremap.o lib/touch.o lib/dmabuf.o \
	lib/ghost.o $(RWMEM_EXTRA_OBJ) \
	$(filter-out $(DEPS_OBJS_DROP),$(DEPS_OBJS_ALL))

ccflags-y += -std=gnu11
ccflags-y += -Wno-declaration-after-statement
ccflags-y += -Wno-unused-variable
ccflags-y += -Wno-unused-function
ccflags-y += -Wno-strict-prototypes
ccflags-y += -DCONFIG_TI_REMAP

ifdef RWMEM_MAPS_FINDVMA
ccflags-y += -DCONFIG_RWMEM_MAPS_FINDVMA
endif
ccflags-y += -I$(src)/lib
ccflags-y += $(addprefix -I$(src)/,$(DEPS_INCS_ALL))

$(info -- KDIR: $(KDIR))
$(info -- MDIR: $(MDIR))
$(info -- ODIR: $(ODIR))
$(info -- TRANSPORT: $(RWMEM_TRANSPORT))
$(info -- STEALTH: $(RWMEM_STEALTH))
$(info -- HIDEDIR: $(RWMEM_HIDEDIR))

all:
	mkdir -p $(ODIR)
	make -C $(KDIR) M=$(ODIR) src=$(MDIR) srcroot=$(MDIR) modules
clean:
	make -C $(KDIR) M=$(ODIR) src=$(MDIR) srcroot=$(MDIR) clean

$(obj)/%.o: $(src)/%.c $(recordmcount_source) FORCE
	$(call if_changed_rule,cc_o_c)
	$(call cmd,force_checksrc)

$(obj)/%.o: $(src)/%.S FORCE
	$(call if_changed_rule,as_o_S)
