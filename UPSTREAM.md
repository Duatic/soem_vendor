# Upstream copy of SOEM

`SOEM/` is a copy of the Simple Open EtherCAT Master library (SOEM), taken from the upstream repository without modification and then changed by the commits that follow the import.

| | |
|---|---|
| Source | https://github.com/OpenEtherCATsociety/SOEM |
| Version | `v1.4.0` (lightweight tag) |
| Commit | `abbf0d42e38d6cfbaa4c1e9e8e07ace651c386fd` ("Fix doxygen build warnings for SOEM 1.4.0 (#312)", 2019-06-13) |
| Licence | GPL-2.0 with the eCos exception, see `SOEM/LICENSE` (SOEM 2.0 and later are GPLv3, so this package stays on 1.4.0) |

The package builds `SOEM/` directly (`CMakeLists.txt`); our changes are listed in `README.md`.

The import commit contains the unmodified upstream tree (`git archive` of the commit above, 142 files).

## Check the copy against upstream

```bash
git clone https://github.com/OpenEtherCATsociety/SOEM /tmp/soem-upstream
mkdir /tmp/pristine /tmp/imported
git -C /tmp/soem-upstream archive --prefix=SOEM/ v1.4.0 | tar -x -C /tmp/pristine
git archive <import commit> SOEM | tar -x -C /tmp/imported
diff -r /tmp/pristine/SOEM /tmp/imported/SOEM        # no output: the import is unmodified
```

## Our changes against upstream

```bash
git diff <import commit> HEAD -- SOEM
```

`<import commit>` is the commit "chore(soem): import SOEM v1.4.0 (abbf0d4) unmodified".
