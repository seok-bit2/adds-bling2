// Effect parameter display names. Must match plugin/BlingEffect.cpp exactly.
module.exports = {
  MATCH_NAME: /^(?:AE\.)?ADDS Bling2$/,
  LOOK: '룩',                 // popup, 0-based index from the panel side
  AMOUNT: '강도',             // 0..150
  LIP_ON: '입술 색 사용',      // checkbox
  LIP_COLOR: '입술 색상',      // color
  LIP_AMOUNT: '입술 진하기',   // 0..100
  ORIGINAL: '원본 보기',       // checkbox
  SHOW_MASK: '인식 영역 보기', // checkbox
  ANALYSIS_ID: '분석 ID',      // 1..999999, 0 = none
  ANALYZE_MODE: '분석 모드'    // checkbox
};
