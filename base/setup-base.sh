# 关键变更：
banner "WJZOS 基础系统安装 — $DISK"
mkdir -p "$MNT/opt/wjzos/config"
mkdir -p "$MNT/opt/wpk/{db,keys,repos,apps}"
cat > "$MNT/opt/wjzos/config/settings.json" <<'JSON'
{ "theme": { "mode": "dark" }, "display": { "camera_position": "top-center" } }
JSON