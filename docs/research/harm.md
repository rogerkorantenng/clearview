# Why a clip gate: harm, cause, courts

All figures are quoted from PubMed abstracts or full court opinions read on 2026-10-04.
US and UK first.

## Bile duct injury kills people, years later
- Flum et al., JAMA 2003 (PMID 14570952). 1,570,361 US Medicare cholecystectomies; 7,911 (0.5%)
  common bile duct injuries. Adjusted hazard of death 2.79 (95% CI 2.71-2.88). Within the 9.2-year follow-up period
  (median survival 5.6 years), 55.2% of patients without and 19.5% with an injury remained alive.
- Elser et al., Ann Surg Open 2023 (PMID 37600869). 769,782 US privately insured patients, 2003-2019.
  Injury needing operative repair: all-cause mortality HR 1.57 (1.38-1.79).
- Mullens et al., JAMA Netw Open 2025 (PMID 40131276). US Medicare 2010-2021, 737,908 patients. Bile duct
  injury about 3 times more common after robotic than laparoscopic cholecystectomy in every risk group.
  New platforms have not removed the problem.
- Pucher et al., Surg Endosc 2018 (PMID 29556977). 151 studies, 505,292 patients: injury rate 0.32-0.52%.

## The cause is what the surgeon thinks they see
- Way et al., Ann Surg 2003 (PMID 12677139). 252 laparoscopic bile duct injuries: a visual perceptual
  illusion was the primary cause in 97%; only 25% were recognised during the operation.
- Stefanidis et al., Surg Endosc 2017 (PMID 27142437, Charlotte, NC). On video, 8 of 10 practising
  surgeons did not achieve the critical view of safety; two of them had dictated that they had.
- Nijssen et al., World J Surg 2015 (PMID 25711485, Netherlands). Operative notes claimed CVS in 80% of
  complicated cases; video review found 10.8%. None of the patients with a biliary injury had CVS.

## What it costs (UK)
- Alkhaffaf & Decadt, Ann Surg 2010 (PMID 20224377). NHS Litigation Authority 1995-2009: 418 claims after
  laparoscopic cholecystectomy, GBP 20.4 million paid; bile duct injury was the most frequent and the most
  likely to succeed; average successful payout GBP 102,827.
- Gossage & Forshaw, Int J Clin Pract 2010 (PMID 21070534). 86% of common bile duct injury claims succeeded.

## In court (US appellate opinions, full text read)
- Vanderhoof v. Berk, 2015 IL App (1st) 132927 (read from the CourtListener copy; the official court
  PDF fetch was not re-checked). The surgeon "severed the patient's common bile duct in
  error after he misidentified it as the cystic duct". The patient died of septic shock. He first said he
  had attempted the critical view, then conceded he had used a different technique. Jury award
  $910,742.79, affirmed. (The operation began laparoscopically and was converted to open before the cut.)
- Back v. Facey, 2026 NY Slip Op 03858 (App. Div. 3d Dept). The surgeon testified that he took "all of
  the necessary steps" to establish the critical view; imaging later showed clips obstructing the common
  bile duct. Interlocutory; no liability finding yet.
- Dyer v. Dalton, 2019-Ohio-602; Estate of Anderson v. Prasad (Iowa Ct. App. 22-0479); Kennelly v. Mid
  Coast Hospital, 2020 ME 115: the argument each time is whether the critical view was really there before
  the clip. Juries go both ways.

## The criteria (Strasberg; SAGES safe cholecystectomy guideline, Brunt et al., Ann Surg 2020, PMID 32404658)
1. The hepatocystic triangle is cleared of fat and fibrous tissue.
2. The lower third of the gallbladder is separated from the liver bed (cystic plate exposed).
3. Two and only two structures enter the gallbladder.
The datasets number them differently (C1 two structures, C2 triangle, C3 plate). The monitor shows names,
never numbers.

## Data used
- SAGES CVS Challenge 2024 (Alapatt, Eckhoff et al., arXiv:2509.17100), CC BY-NC 4.0.
  https://huggingface.co/datasets/CAMMA-public/SAGES_CVS_Challenge_2024
- Endoscapes2023 (Murali, Alapatt, Mascagni et al., arXiv:2312.12429; Sci Data 2025, PMID 40000637),
  CC BY-NC-SA 4.0. https://github.com/CAMMA-public/Endoscapes
- Cholec80 (Twinanda et al., IEEE TMI 2017), CC BY-NC-SA 4.0, instrument presence labels.
  http://camma.u-strasbg.fr/datasets
All three are non-commercial. Nothing from them is committed to this repository; tools/data/ fetches
them from their publishers.
