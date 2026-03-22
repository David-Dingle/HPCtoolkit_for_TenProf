#!/usr/bin/sh

# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

if [ -x /usr/bin/pixi ]; then
  echo "Pixi is already installed."
  exit 1
fi

export PIXI_BIN_DIR=/usr/bin/
export PIXI_NO_PATH_UPDATE=1
curl -fsSL https://pixi.sh/install.sh | sh
