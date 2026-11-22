# 从 sky2.h 抽取常量, 输出成 C 可见的 "名字 = 值" 列表
$h = Get-Content 'E:\toolchain\ref\sky2.h' -Raw
$names = @(
 'Q_R1','Q_R2','Q_T1','Q_T2','Q_XS1','Q_XS2','Q_RX','Q_TX',
 'Q_CSR','Q_WM','Q_TEST','Q_AL','Q_DONE',
 'BMU_CLR_RESET','BMU_OPER_INIT','BMU_FIFO_OP_ON','BMU_WM_DEFAULT','BMU_STOP',
 'RB_CTRL','RB_START','RB_END','RB_WP','RB_RP','RB_RX_UTHP','RB_RX_LTHP',
 'RB_RX_UTPP','RB_RX_LTPP','RB_ENA_STFWD','RB_ENA_OP_MD','RB_RST_CLR',
 'PREF_UNIT_CTRL','PREF_UNIT_RST_SET','PREF_UNIT_RST_CLR','PREF_UNIT_ADDR_HI',
 'PREF_UNIT_ADDR_LO','PREF_UNIT_LAST_IDX','PREF_UNIT_OP_ON',
 'OP_RXSTAT','OP_TXINDEXLE','OP_RXCHECKSUM','OP_RXNOCHECKSUM','OP_RXSTOP',
 'GMR_FS_LEN','GMR_FS_VLAN','GMR_FS_RX_OK','GMR_FS_GOOD_CHK','GMR_FS_BAD_CHK','GMR_FS_RUNT',
 'GM_GP_CTRL','GM_RX_CTRL','GM_TX_CTRL','GM_SRC_ADDR_1L','GM_SRC_ADDR_1H',
 'GM_SRC_ADDR_2L','GM_SRC_ADDR_2H','GM_RXCR_UCF_ENA','GM_RXCR_MCF_ENA','GM_RXCR_CRC_DIS',
 'GM_GPCR_GMSK','GM_GPCR_SPEED_1000','GM_GPCR_SPEED_100','GM_GPCR_DUP_FULL',
 'GM_GPCR_FC_TX_DIS','GM_GPCR_FC_RX_DIS','GM_GPCR_TXEN_ENA','GM_GPCR_RXEN_ENA',
 'GM_GPCR_PROM_ENA','GM_GPCR_BURST_ENA','GM_GPCR_SPEED_MSK','GM_GPCR_DUP_MSK',
 'GPC_RST_SET','GPC_RST_CLR','GMC_RST_SET','GMC_RST_CLR',
 'GMAC_CTRL','GPHY_CTRL','GMAC_IRQ_MSK','GMAC_IRQ_SRC',
 'GM_TX_FLOW_CTRL','GM_TX_PARAM','GM_SERIAL_MODE','GM_TX_IRQ_MSK','GM_RX_IRQ_MSK',
 'GM_TR_IRQ_MSK','GM_MC_ADDR_H1','GM_PHY_ADDR',
 'RX_GMF_CTRL_T','RX_GMF_FL_MSK','RX_GMF_FL_THR','TX_GMF_CTRL_T','TX_GMF_EA',
 'GMF_RST_CLR','GMF_OPER_ON','GMF_RX_F_FL_ON','GMF_RX_OVER_ON','GMR_FS_ANY_ERR',
 'RX_GMF_FL_THR_DEF',
 'B0_POWER_CTRL','PC_VAUX_ENA','PC_VCC_ENA','PC_VAUX_OFF','PC_VCC_ON',
 'B2_Y2_CLK_CTRL','Y2_CLK_DIV_DIS','B2_Y2_CLK_GATE',
 'B0_CTST','Y2_LED_STAT_ON',
 'PHY_MARV_CTRL','PHY_MARV_AUNE_ADV','PHY_MARV_AUNE_LP',
 'PHY_CT_RESET','PHY_CT_ANE','PHY_CT_PDOWN','PHY_CT_RESTART_AN',
 'PHY_M_AN_10_FD','PHY_M_AN_10_HD','PHY_M_AN_100_FD','PHY_M_AN_100_HD',
 'PHY_M_AN_PC','PHY_M_AN_ASP',
 'PHY_MARV_STAT','PHY_STAT_LINK','PHY_STAT_ANEG','PHY_MARV_ID0','PHY_MARV_ID1',
 'B2_RAM_BUF','B6_RAM_BUF','RAM_TOP','RAM_SIZE'
)
foreach ($n in $names) {
  $m = [regex]::Match($h, "(?m)^\s*#define\s+$n\s+([^\r\n/]+)")
  if ($m.Success) { "{0,-24} = {1}" -f $n, $m.Groups[1].Value.Trim() }
  else {
    $m2 = [regex]::Match($h, "(?m)^\s*$n\s*=\s*([^,\r\n]+)")
    if ($m2.Success) { "{0,-24} = {1}" -f $n, $m2.Groups[1].Value.Trim() }
    else { "{0,-24} = ??" -f $n }
  }
}
"`n=== 宏 ==="
foreach ($mac in 'SK_REG','SK_GMAC_REG','RB_ADDR','Y2_QADDR','Q_ADDR') {
  $m = [regex]::Match($h, "(?ms)^.*?#\s*define\s+$mac\b.*?\n")
  $m2 = [regex]::Match($h, "(?m)^\s*#define\s+$mac\b[^\r\n]*(\r?\n\s+[^\r\n#]*)?")
  if ($m2.Success) { $m2.Value.Trim() }
}
"`n=== opcode 枚举 ==="
$m3 = [regex]::Match($h, "(?s)enum\s+sky2_opcode\s*\{(.*?)\}")
if ($m3.Success) { $m3.Groups[1].Value }
