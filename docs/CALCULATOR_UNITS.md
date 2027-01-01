# Add calculator units

[Team measures](../plugins/measures/switchblade.toml) is a package with no
code. Test it with `keystack ext test plugins/measures`. Copy the folder into
your extensions directory and reload. Search for **3 smoots in cm** (510.54 cm)
or **510.54 cm to smt** (3 smoot). Return copies the number and records the
conversion in calculator history, just like built-in units. Turn the package off
in Settings → Extensions to stop using it. No worker or approval is needed.

Use schema 2, ABI 1 and features 2. The only tables are up to 32 such entries:

~~~toml
[[units]]
name = "smoot"
aliases = ["smoots", "smt"]
kind = "length"
factor = "1.7018"
~~~

Use 1–32 ASCII letters for a name or symbol, case insensitive. List plurals
explicitly among up to eight optional aliases. Type both units in the query.
Built-in spellings (including plurals) and duplicate spellings within a package
are refused. Live currency codes have priority. Among packages the first
enabled slug in alphabetical order wins for each spelling.

The factor is an exact positive decimal string (up to 15 digits, no exponent)
in metres for length, grams for mass, seconds for time, bytes for data,
metres per second for speed, litres for volume and pixels for css. Calculations
and display use the calculator’s usual floating point precision. Currency,
crypto and temperature are not extensible. For a new kind, give two or more
units the same short slug and choose their factors relative to a common base.
New kinds belong to one package: **2 sprints in points** is 48 in the example.
