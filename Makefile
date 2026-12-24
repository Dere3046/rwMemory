obj-m := rwmem.o

KDIR := $(KDIR)
MDIR := $(realpath $(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ODIR := $(MDIR)/out/$(VER)

# transport mode syscall sock none
RWMEM_TRANSPORT ?= syscall

ifeq ($(RWMEM_TRANSPORT),syscall)
DEPS := KernCall Type_info
RWMEM_TRANS_OBJ := src/rwmem_sc.o
ccflags-y += -DCONFIG_RWMEM_TRANSPORT_SYSCALL
ccflags-y += -DCONFIG_KERNSC_PATCH
ccflags-y += -DCONFIG_KERNSC_DISCOVER
ccflags-y += -DHK_NO_INLINE -DHK_NO_KPROBE -DHK_NO_KRETPROBE
ccflags-y += -DHK_NO_PTR -DHK_NO_SLOT -DHK_NO_SIGHOOK -DHK_NO_SIGNAL
ccflags-y += -DHK_NO_REDIR -DHK_NO_INSPECT -DHK_NO_HOOK -DHK_NO_XREF
ccflags-y += -DHK_NO_CFI -DHK_NO_LSM -DHK_NO_BINDER -DHK_NO_OWN
DEPS_OBJS_DROP := \
	deps/KernCall/lib/sc_sock.o \
	deps/KernCall/lib/sc_slide.o \
	deps/Type_info/lib/dwarf.o \
	deps/Type_info/lib/slide.o \
	deps/HooKern/lib/hk_ksym.o \
	deps/HooKern/lib/hk_ptr.o \
	deps/HooKern/lib/hk_slot.o \
	deps/HooKern/lib/hk_inline.o \
	deps/HooKern/lib/hk_inline_stub.o \
	deps/HooKern/lib/hk_kprobe.o \
	deps/HooKern/lib/hk_redir.o \
	deps/HooKern/lib/hk_kretprobe.o \
	deps/HooKern/lib/hk_inspect.o \
	deps/HooKern/lib/hk_hook.o \
	deps/HooKern/lib/hk_sighook.o \
	deps/HooKern/lib/hk_signal.o \
	deps/HooKern/lib/hk_cfi.o \
	deps/HooKern/lib/hk_binder.o \
	deps/HooKern/lib/hk_lsm.o \
	deps/HooKern/lib/hk_xref.o \
	deps/HooKern/lib/hk_own.o
else ifeq ($(RWMEM_TRANSPORT),sock)
DEPS := KernCall Type_info
RWMEM_TRANS_OBJ := src/rwmem_sock.o
ccflags-y += -DCONFIG_RWMEM_TRANSPORT_SOCK
DEPS_OBJS_DROP := \
	deps/KernCall/lib/sc.o \
	deps/KernCall/lib/sc_slide.o \
	deps/Type_info/lib/dwarf.o \
	deps/Type_info/lib/slide.o \
	deps/HooKern/lib/hk.o \
	deps/HooKern/lib/hk_ksym.o \
	deps/HooKern/lib/hk_patch.o \
	deps/HooKern/lib/hk_flush.o \
	deps/HooKern/lib/hk_ptr.o \
	deps/HooKern/lib/hk_slot.o \
	deps/HooKern/lib/hk_inline.o \
	deps/HooKern/lib/hk_inline_stub.o \
	deps/HooKern/lib/hk_kprobe.o \
	deps/HooKern/lib/hk_redir.o \
	deps/HooKern/lib/hk_kretprobe.o \
	deps/HooKern/lib/hk_inspect.o \
	deps/HooKern/lib/hk_hook.o \
	deps/HooKern/lib/hk_sighook.o \
	deps/HooKern/lib/hk_signal.o \
	deps/HooKern/lib/hk_cfi.o \
	deps/HooKern/lib/hk_binder.o \
	deps/HooKern/lib/hk_lsm.o \
	deps/HooKern/lib/hk_xref.o \
	deps/HooKern/lib/hk_own.o
else ifeq ($(RWMEM_TRANSPORT),none)
DEPS := Type_info
RWMEM_TRANS_OBJ :=
DEPS_OBJS_DROP := \
	deps/Type_info/lib/dwarf.o \
	deps/Type_info/lib/slide.o
else
$(error unknown RWMEM_TRANSPORT=$(RWMEM_TRANSPORT))
endif

include $(MDIR)/mk/deps.mk

rwmem-y := src/rwmem_main.o $(RWMEM_TRANS_OBJ) lib/rwmem.o lib/rwmem_req.o \
	lib/rwmem_proc.o lib/ioremap.o lib/touch.o lib/dmabuf.o \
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
