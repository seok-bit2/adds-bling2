// Effect parameter display names. Must match plugin/BlingEffect.cpp exactly.
// ASCII on purpose: Premiere reads effect param names in the app's locale encoding, not UTF-8.
module.exports = {
  MATCH_NAME: /^(?:AE\.)?ADDS Bling2$/,
  LOOK: 'Look',                 // popup, 0-based index from the panel side
  AMOUNT: 'Amount',             // 0..150
  LIP_ON: 'Lip Color On',      // checkbox
  LIP_COLOR: 'Lip Color',      // color
  LIP_AMOUNT: 'Lip Amount',   // 0..100
  ORIGINAL: 'Show Original',       // checkbox
  SHOW_MASK: 'Show Mask', // checkbox
  ANALYSIS_ID: 'Analysis ID',      // 1..999999, 0 = none
  ANALYZE_MODE: 'Analyze Mode'    // checkbox
};
