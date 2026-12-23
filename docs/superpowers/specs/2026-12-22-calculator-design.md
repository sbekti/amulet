# Calculator: design

An installable app for the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm: a calculator, and a page that works out tips.

## Goals

- A quick sum or tip without a phone, with keys and results that work as a phone's do.
- One small app file. The firmware gains only the app's icon.

Not goals: history, memory keys, scientific functions, unit or currency conversion.

## What similar apps do

| App | What it does |
|---|---|
| [Apple Watch](https://support.apple.com/guide/watch/calculator-apdc0baea711/watchos) | Arithmetic, tips, and splitting the check |
| [InfiniTime](https://github.com/InfiniTimeOrg/InfiniTime/blob/main/src/displayapp/screens/Calculator.cpp) | Four rows of four: + and − share a key, × and ÷ too |
| [Bangle.js](https://github.com/espruino/BangleApps/tree/master/apps/calculator) | Five rows of four with AC, ± and %, or a digits page and two others |

## Keys

    AC  +/-  %   ÷
    7    8   9   ×
    4    5   6   −
    1    2   3   +
    0    .   ⌫   =

- The number takes 32 dp at the top, the page dots 8 dp at the foot, and each key 56 × 40 dp of touch with no gaps between. Wear OS
  asks for 48 dp and [allows 40](https://developer.android.com/training/wearables/accessibility) on small screens.
- The fonts apps can use have no ±, and no ÷ either: a colon over the minus icon makes one.
- There is no room for the whole sum, so the operator waiting for its second number stays lit.
- The right button is =, left is Back, middle is Home.

## Arithmetic

- × and ÷ go before + and −: 2 + 3 × 4 is 14.
- After + or −, % is that share of the first number: 100 + 10 % is 110. Otherwise it divides by 100.
- Results show up to 12 digits, so the smallest is 0.00000000001. Dividing by zero or a larger result shows "Error", and
  the next key starts from 0.
- An operator pressed by mistake can be replaced by another, or taken back with ⌫.
- The number shown is saved when the app closes, and is back when it opens.

## Tips

- Swipe left from the keys, as for Music's visualizer. Swipe right or the left button goes back.
- The bill is the number on the keys' page. Rows for 10, 15, 18 and 20 % show the tip, rounded to cents, and the total.
- A bill over 8,000 gets no tips: the columns have room for 9,999.99.
- − and + set how many people share, up to 20. From two, a third column shows what each pays, rounded up so the shares cover the bill.

## Approaches

| Approach | Trade-off |
|---|---|
| **An app with the page inside (chosen)** | Installed and updated by itself. Uses only what the apps API has |
| A screen in the firmware | Always there, but every build carries it |
| Four rows of keys | 48 dp keys, but no AC, ± or % |
