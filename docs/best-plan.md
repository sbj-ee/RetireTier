# Find my best plan

Social Security ages, Roth conversions and withdrawals affect each other:
claiming later leaves more low-tax years to convert in, and a conversion can
raise the tax on Social Security. **Find my best plan** searches them
together, and says in plain words what the best plan it found does.

In the desktop app, choose **Find my best plan** on the toolbar. On the
command line:

```
retiretier-cli best rules docs/example-claiming.json
retiretier-cli best rules docs/example-claiming.json -o summary.html --returns data/returns/us-annual.json --stocks 0.6
```

It starts from the base plan and changes nothing in the file. The people,
balances, spending, returns and length of the plan stay as you wrote them.

## What it tries

- **Social Security**: each person's claiming age from 62 to 70, in whole
  years, for benefits that come from a PIA and aren't claimed yet. For a
  widowed person it also tries when to start the survivor benefit.
- **Roth conversions**: none, or up to the top of the 10%, 12%, 22% or 24%
  bracket, in several spans of years, with or without a Medicare premium
  (IRMAA) or premium tax credit limit.
- **Withdrawals**: whether spending keeps to the same limits, and whether the
  brokerage account or traditional accounts pay first.

These are the settings of the [strategy search](strategy-search.md), tried
together with the ages. The best covers the most spending; among those that
cover the same, it leaves the most after tax at the end of the plan.

With 10,000 combinations or fewer, every one is tried (`--try-all` changes the
number). With more, it tries every strategy at a spread of ages, then every age
with the leading strategies, until neither helps. The result then says that not
every combination was tried: a slightly better one may exist.

If the plan has no `ending_traditional_tax_rate`, it takes 22% on traditional
money left at the end, and says so.

## What it shows

- What to do: when each person claims, how much to convert and until when, and
  where spending comes from.
- How much more it leaves than your plan, and which part matters most.
- The same comparison if the plan ended 10 or 5 years sooner, or 5 years later.
- How both plans hold up in past markets, with the stock share and
  yearly fees set on the **Stress test** tab (`--stocks` and `--fees`).
- Other plans that do nearly as well. One may suit you better.

**Save as a variant** adds the choices to your plan file, to see year by year.
Your own plan stays the base. The variant keeps its own copy of the people and
their balances, so if you change those later, search again and save a new one.

## A summary for your accountant

**Summary for your accountant…** (or `-o` on the command line) makes a page to
print or save as a PDF: what the plan suggests, how it compares, the amounts
to convert and withdraw each year, what it assumes, and questions to ask. It
holds names and amounts from your plan, so keep it as private as the plan.

## What to keep in mind

It is the best under the plan's assumptions, not a guarantee or advice. The
length of the plan matters most for Social Security: a plan that ends early
makes claiming early look better than it may be. Set the last year to when the
younger of you is 95, and try other lengths, returns and inflation too.
