New-NetFirewallRule -DisplayName "WJZOS reg server 8080" -Direction Inbound -Protocol TCP -LocalPort 8080 -Action Allow -Profile Any | Out-Null
