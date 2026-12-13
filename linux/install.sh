#!/usr/bin/env bash
set -euo pipefail

INSTALL_DIR="$HOME/.local/share/virtual-mouse"
BIN_DIR="$HOME/.local/bin"
APP_DIR="$HOME/.local/share/applications"

echo "Installing Virtual Mouse to $INSTALL_DIR..."
mkdir -p "$INSTALL_DIR" "$BIN_DIR" "$APP_DIR"

cp -r virtual_mouse models "$INSTALL_DIR/"
if [ -d "lib" ]; then
  cp -r lib "$INSTALL_DIR/"
fi
chmod +x "$INSTALL_DIR/virtual_mouse"

cat > "$BIN_DIR/virtual-mouse" <<EOF
#!/usr/bin/env bash
export LD_LIBRARY_PATH="$INSTALL_DIR/lib:\${LD_LIBRARY_PATH:-}"
exec "$INSTALL_DIR/virtual_mouse" "\$@"
EOF
chmod +x "$BIN_DIR/virtual-mouse"

cat > "$APP_DIR/virtual-mouse.desktop" <<EOF
[Desktop Entry]
Name=Virtual Mouse
Comment=Camera Virtual Mouse (Right hand mouse, Left hand window gestures)
Exec=$BIN_DIR/virtual-mouse
Terminal=true
Type=Application
Categories=Utility;Accessibility;
EOF

# Allow non-root access to /dev/uinput across Ubuntu/Debian/Kali/Arch/Fedora
if [ ! -e /etc/udev/rules.d/99-virtual-mouse-uinput.rules ]; then
  echo ""
  echo "Configuring /dev/uinput permissions (may prompt for sudo password)..."
  echo 'KERNEL=="uinput", MODE="0660", GROUP="input", OPTIONS+="static_node=uinput"' | sudo tee /etc/udev/rules.d/99-virtual-mouse-uinput.rules >/dev/null
  sudo udevadm control --reload-rules && sudo udevadm trigger || true
  sudo usermod -aG input "$USER" || true
  sudo modprobe uinput || true
fi

echo ""
echo "Done! Run 'virtual-mouse' from your terminal or app menu."
echo "Note: If /dev/uinput permission was just added, log out & back in once (or run 'newgrp input')."
