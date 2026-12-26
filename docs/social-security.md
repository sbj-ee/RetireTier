# Social Security claiming age

Give each person's primary insurance amount (PIA) and a claiming age, and a
plan works out the monthly benefit from the regulations: the reduction for
claiming early, delayed retirement credits for waiting, a spouse's benefit and
a survivor benefit. `retiretier-cli claiming` runs the plan for every
combination of claiming ages and shows which leaves the most. The desktop app
has the same comparison on its **Claiming ages** tab.

```
retiretier-cli claiming rules docs/example-claiming.json --horizons 2045,2056
retiretier-cli claiming rules docs/example-claiming.json --ages 62,66y6m,70
retiretier-cli report rules docs/example-claiming.json -o report.html --claiming all
```

## In a plan

| Field (each person) | Meaning |
|---|---|
| `social_security_pia` | The PIA a month, in dollars of the plan's `start_year`, as on the person's Social Security statement (a multiple of 10 cents). Replaces `social_security_annual` and `social_security_start_year`. In a joint plan both people need one, or neither. |
| `social_security_claim_age` | `"62"` to `"70"`, or with months: `"66y6m"`. Required with a PIA. |
| `late_spouse` | A plan for one person already widowed: the spouse's `birth_date`, `death_date` (before `start_year`), `social_security_pia`, and `social_security_claim_age` if they had claimed. See [Already widowed](#already-widowed). |
| `survivor_benefit_age` | Joint plans, or with `late_spouse`: the age at which to take a survivor benefit after the spouse's death, at least 60. By default it starts at the earliest month: the month of death, or 60. Also with `social_security_annual`, which takes the deceased's claiming age to be their age in `social_security_start_year` (plan-format.md, A death). |

Someone already receiving benefits gives the claiming age they started at.

Each plan year reports each person's Social Security received in the year and
`social_security_monthly`, November's benefit. The notes say when each
benefit starts and how much it is.

## How the benefit is worked out

References are to 20 CFR part 404 unless marked POMS. Every rate is in the
rules files (`ss.*` in rules/us-federal), with its source.

- **Age.** A person reaches an age the day before the birthday (404.102), so
  someone born on the 1st reaches each age in the month before.
- **Full retirement age** by birth year (404.409(a)): 66 for 1943-1954, then
  two months more a year to 67 for 1960 and later. Survivors have their own
  table (404.409(b)): 67 from 1962.
- **First month.** Benefits start in the month the claiming age is reached.
  Before full retirement age, a person must be 62 throughout the month
  (404.311(a)), so most people who claim at 62 start the month after their
  birthday.
- **Claiming early** (404.410(a)): 5/9 of 1% for each of the first 36 months
  before full retirement age, 5/12 of 1% for each month after that. The
  reduction is rounded up to the dime.
- **Waiting** (404.313): 2/3 of 1% for each month after full retirement age,
  up to 70, rounded down to the dime. Credits earned in the year of claiming
  count from the next January, unless the person claims in the month they
  turn 70.
- **Spouse's benefit** (404.333, 404.407, 404.410(b), 404.411(d)): half the
  other spouse's PIA (rounded down to the dime), from when both have claimed.
  Only the part above the person's own PIA is paid. If that part starts before
  full retirement age, it is reduced 25/36 of 1% a month for 36 months, then
  5/12 of 1%. Someone who claims their own benefit at or after full retirement
  age gets half the other's PIA less their own benefit, if that is more than 0.
- **Survivor benefit** (404.338, 404.410(c), POMS RS 00615.320): the deceased's
  PIA plus any delayed retirement credits up to the month of death. If they
  claimed before full retirement age, it is limited to the larger of their
  reduced benefit and 82.5% of their PIA. Taken before the survivor's full
  retirement age, it is reduced by up to 28.5%, in proportion to the months
  from 60. The survivor receives the larger of this and their own benefit.
- **Switching between them.** Survivor benefits are outside deemed filing, so
  a survivor can take one benefit first and the other later, and starting one
  early doesn't reduce the other. The two ages say which comes first:
  `"survivor_benefit_age": "60"` with `"social_security_claim_age": "70"`
  takes the survivor benefit while their own earns credits;
  `"social_security_claim_age": "62"` with `"survivor_benefit_age": "67"`
  does the reverse. Each month pays the larger of those that have started.
  Give each order its own variant to compare them.
- **Cost-of-living adjustments** apply to the PIA each year from the plan's
  second year (the published `ss.cola` where there is one, else `ss_cola`),
  rounded down to the dime (415(i)). The benefit a month is then rounded down
  to the dollar (404.304(f)).
- **Payment timing.** The benefit for a month is paid in the next month, so a
  calendar year receives December of the year before through November, and
  that is what is taxed.

## Already widowed

Someone whose spouse died before the plan starts plans as one person, with
the spouse's record:

```json
"people": [{
  "name": "Lee", "birth_date": "1964-03-15",
  "social_security_pia": "2000", "social_security_claim_age": "70",
  "survivor_benefit_age": "62",
  "late_spouse": {
    "birth_date": "1958-02-10", "death_date": "2024-08-10",
    "social_security_pia": "2400", "social_security_claim_age": "65"
  }
}]
```

- The late spouse's PIA is in dollars of `start_year`, with the raises since
  the death. Social Security can tell a survivor the amount.
- Leave out their claiming age if they hadn't started benefits.
- Give your own PIA and claiming age too: `"0"` if you have no record of your
  own.
- If you already receive the survivor benefit, `survivor_benefit_age` is the
  age you started it.
- For a death in the plan's first year or later, plan for two people with a
  `death_date`.

The survivor benefit, switching and the earnings test then work as after a
death in the plan. The plan doesn't check whether you qualify: a survivor
generally needs to have been married at least nine months and, if they
remarried, to have done so at 60 or later. Benefits withheld before the plan
starts aren't known to it, so they don't raise the benefit later.

## Working while receiving benefits: the earnings test

Before full retirement age, wages withhold benefits (20 CFR 404.415 to
404.439). Each person's own `wages` count, as the plan has them for the
year: before pre-tax 401(k) deferrals, and prorated to `retirement_date`.

- **How much.** Wages over the year's exempt amount withhold $1 of benefits
  for every $2 (404.430(b)). In the year full retirement age is reached, only
  the wages of the months before that month count, against a higher amount,
  and $1 is withheld for every $3. The amounts are rules
  (`ss.earnings_test.under_fra_annual`, `ss.earnings_test.fra_year_annual`):
  $24,480 and $65,160 in 2026, $25,560 and $67,920 in 2027, indexed by average
  wages after that.
- **Which months.** Benefits are withheld month by month from January, never
  for full retirement age or later (404.434(a), 404.435(a)(3)). The last month
  is partly paid (404.439). December's benefit, paid in January, is withheld
  from the next year's payments.
- **The grace year** (404.435(b)(1)): the first year with a month in which the
  person is entitled and earns no more than 1/12 of the exempt amount (a
  non-service month). That year, such months are paid whatever the year's
  wages, so retiring and claiming in the same year usually withholds only the
  months before retirement. Wages are taken as earned evenly over the months
  worked.
- **Recalculated at full retirement age** (404.412): months withheld no longer
  count as months of early entitlement, so from full retirement age the
  benefit is as if it had started that many months later.

A survivor's wages withhold a survivor benefit the same way, also when it
starts before their own benefit (404.415(a)). The test ends at full retirement
age for retirement benefits, not the survivor table's. Months withheld stop
reducing a survivor benefit at 62 and again at survivor full retirement age
(404.412(b)); a month withheld in part counts as withheld.

The notes say how much is withheld each year, from which month, and when the
benefit is recalculated. Benefits withheld are not received, so they are not
taxed.

These rules were checked against the worked examples in 404.410 and 404.313
and in POMS RS 00615.320, and a golden test
(tests/golden/plan/ss-claiming-2026.json) checks eight households year by year
against an independent calculation.

## The comparison

`retiretier-cli claiming` runs the plan for every combination of claiming
ages and measures each at one or more horizons: the end of a plan year. A
horizon is useful as a life-expectancy question. If both of you are gone by
2045, which claiming ages would have left the most? Waiting usually loses
before about 80 and wins after, so try more than one.

| Flag | |
|---|---|
| `--ages A,B,...` | Claiming ages to try, for each person (default: 62 to 70 in whole years). |
| `--survivor-ages A,B,...` | Ages to start a survivor benefit, at least 60 (see below). |
| `--horizons Y,Y,...` | Years at whose end to measure (default: `end_year`). |
| `--threads N` | Threads to use (default: all cores). |
| `--real` | Show values, Social Security and tax in start-year dollars (see [plan-format.md](plan-format.md#start-year-dollars)). |

For each horizon it prints a grid (rows the first person's age, columns the
second's) of the after-tax value at the end of that year, in thousands of
dollars, when `ending_traditional_tax_rate` is set, or of the balances
otherwise. It marks the best cell `*` and the plan's own choice `<`. A run
that leaves spending unfunded is marked `!` and shown less its shortfall, and
it counts as best only if every run falls short. Below each grid are the best
choice and the plan's choice, with the Social Security received and tax paid
up to then.

Each cell is a whole plan run, so taxes, IRMAA, RMDs, conversions and the
order of withdrawals all follow from the claiming ages. Values are in nominal
dollars. A `death_date` in the plan is the death the comparison assumes.

### Your own benefit or the survivor benefit first

When the plan has a survivor (a `death_date`, or `late_spouse`), a second grid
compares the two benefits' ages: rows the survivor's own claiming age, columns
the age they start the survivor benefit. The other person's claiming age stays
as the plan has it. For one person already widowed, this grid replaces the
single row.

```
retiretier-cli claiming rules docs/example-widowed.json --horizons 2040,2054
```

The columns run from the first month the survivor benefit could start (not
before the plan does) to survivor full retirement age, after which waiting
adds nothing, plus the plan's own choice. There is no grid when that leaves
nothing to choose: the death comes after survivor full retirement age, or the
survivor benefit has started before the plan. With no `survivor_benefit_age`
it starts as early as possible, so someone widowed who hasn't claimed it yet
should give the age they have in mind. `--survivor-ages` tries the ages you
name instead; an age before the first possible month counts as that month.

`retiretier-cli report ... --claiming all` (or a list of ages, as with
`--ages`) adds the same grid to the HTML report. `--claiming-horizons`
chooses the horizons there; the report switches between them. A survivor's grid
is added too.

## Not modeled

- The family maximum, and benefits for children or for a child in care.
- In the earnings test: self-employment; `recurring_income` wages, which
  belong to no one (a plan with them and someone receiving benefits early
  says so); charging a worker's excess earnings against a spouse's benefit on
  their record (404.434(b)(1)): each person's wages withhold only their own
  benefits; grace years after the first (404.435(b)(2)); and plans using
  `social_security_annual`, which has no claiming age.
- Survivor benefits for someone who has remarried and plans with their new
  spouse.
- Divorced spouses and disability benefits. (The windfall elimination
  provision and the government pension offset no longer apply: the Social
  Security Fairness Act repealed them for benefits payable after December
  2023.)
- Restricted applications: for anyone born after January 1, 1954, filing
  for one's own or a spouse's benefit files for both (deemed filing), as the
  rules above assume.
- Withdrawing an application, or suspending benefits to earn credits.
- The PIA itself: it comes from the person's earnings record and is not
  recomputed from wages in the plan.
