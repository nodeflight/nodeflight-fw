# The Arm Toolchain for Embedded (ATfE) of the build, sourced by configure.sh,
# which downloads it, and by the tools that use its programs. The paths are
# relative to the root of the repository.

ATFE_VERSION=23.1.0
ATFE_SHA256=a7be511613af15151c93961ad39c8cf9ae6889a453c8b547f42f4051a416dc8e
ATFE_NAME=ATfE-${ATFE_VERSION}-Linux-x86_64
ATFE_URL=https://github.com/arm/arm-toolchain/releases/download/release-${ATFE_VERSION}-ATfE/${ATFE_NAME}.tar.xz
ATFE_DIR=assets/${ATFE_NAME}
