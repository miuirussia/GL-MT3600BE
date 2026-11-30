include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=forkop-relay
PKG_VERSION:=0.3.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0
PKG_LICENSE_FILES:=COPYING
PKG_BUILD_DIR:=$(KERNEL_BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)

include $(INCLUDE_DIR)/package.mk

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)/src
	$(CP) ./src/*.c ./src/*.h ./src/Kbuild $(PKG_BUILD_DIR)/src/
	$(CP) ./COPYING $(PKG_BUILD_DIR)/COPYING
endef

define Build/Compile
	+$(MAKE) $(KERNEL_MAKEOPTS) M="$(PKG_BUILD_DIR)/src" \
		FORKOP_RELAY_VERSION="$(PKG_VERSION)" modules
endef

define KernelPackage/forkop-relay
  SECTION:=kernel
  CATEGORY:=Kernel modules
  SUBMENU:=Network Support
  TITLE:=forkop_relay - kernel relay for obfuscated NativeWG tunnels
  DEPENDS:=+kmod-udptunnel4
  AUTOLOAD:=$(call AutoLoad,90,forkop_relay)
  FILES:=$(PKG_BUILD_DIR)/src/forkop_relay.ko
endef

$(eval $(call KernelPackage,forkop-relay))
