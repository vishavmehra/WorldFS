"""SEC-68: the class table is read by two programs, qnx/scene/mass.c and hosted.load_classes, and
they must accept and refuse the same bytes. The shared vectors are tests/vectors/class_table/*.csv:
one table per case, and its first line says what both readers must do with it:

    # expect: accept          or          # expect: refuse

(Both readers skip a line that starts with "#", so the expectation travels inside the file the
readers parse.) "refuse" means the reader reports the table as bad: hosted.load_classes raises
ConfigError; mass_parse_table returns -1 or counts a bad row (n_bad > 0). "accept" means no error
and no bad row. The C test of lane L4 reads the same files. No network, no model."""
import re
from pathlib import Path

import pytest

from test_coproc_hosted_fakes import ROOT, block_network, hosted  # noqa: F401

VECTORS = ROOT / "tests" / "vectors" / "class_table"
FILES = sorted(VECTORS.glob("*.csv"))
# bom-ok starts with a UTF-8 byte order mark, so the expectation may follow one
EXPECT_RE = re.compile(rb"\A(?:\xef\xbb\xbf)?# expect: (accept|refuse)\r?\n")


def expectation(path):
    m = EXPECT_RE.match(path.read_bytes())
    assert m, f"{path.name}: the first line must be '# expect: accept' or '# expect: refuse'"
    return m.group(1).decode()


def test_the_vector_set_is_there_and_covers_both_answers():
    assert len(FILES) >= 15
    answers = [expectation(f) for f in FILES]
    assert answers.count("accept") >= 4 and answers.count("refuse") >= 11
    assert (VECTORS / ".gitattributes").read_text().strip() == "* -text"   # bytes stay as they are


@pytest.mark.parametrize("path", FILES, ids=[f.stem for f in FILES])
def test_load_classes_does_what_the_vector_says(path):
    if expectation(path) == "accept":
        table = hosted.load_classes(path)
        assert "unknown" in table
    else:
        with pytest.raises(hosted.ConfigError):
            hosted.load_classes(path)


def test_the_shipped_table_is_an_accept_case():
    table = hosted.load_classes(ROOT / "data" / "class_properties.csv")
    assert table["vial"].fragile is True and table["gear"].fragile is False
    assert table["unknown"].fragile is True


def test_flags_are_exactly_0_or_1_in_every_flag_column(tmp_path):
    head = "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on\n"
    ok = head + "gear,7800,0.7,0,0,1,1\nunknown,1000,0.5,1,0,1,0\n"
    p = tmp_path / "t.csv"
    p.write_text(ok, encoding="utf-8")
    assert hosted.load_classes(p)["gear"].fragile is False
    for col in range(3, 7):                      # fragile, container, graspable, stack_on
        for bad in ("true", "yes", "2", "01", "1.0", "-1", ""):
            row = ["gear", "7800", "0.7", "0", "0", "1", "1"]
            row[col] = bad
            p.write_text(head + ",".join(row) + "\nunknown,1000,0.5,1,0,1,0\n", encoding="utf-8")
            with pytest.raises(hosted.ConfigError):
                hosted.load_classes(p)


@pytest.mark.parametrize("number", ["7_800", "0x10", "inf", "-inf", "nan", "1e3", "5e-1", ".5", "5.",
                                    "+5", "-5", "1,5", "٣", "7800 0", ""])
def test_a_number_is_a_plain_decimal(tmp_path, number):
    p = tmp_path / "t.csv"
    for col in ("density_kg_m3", "fill_factor"):
        row = {"density_kg_m3": "7800", "fill_factor": "0.7"}
        row[col] = number
        p.write_text("class,density_kg_m3,fill_factor,fragile\n"
                     f'gear,{row["density_kg_m3"]},{row["fill_factor"]},0\nunknown,1000,0.5,1\n',
                     encoding="utf-8")
        with pytest.raises(hosted.ConfigError):
            hosted.load_classes(p)


def test_a_flag_or_number_may_have_spaces_and_tabs_around_it_as_the_c_reader_trims_them(tmp_path):
    p = tmp_path / "t.csv"
    p.write_text("class,density_kg_m3,fill_factor,fragile\n"
                 "gear, 7800\t,0.70 , 0 \nunknown,1000,0.5,\t1\n", encoding="utf-8")
    table = hosted.load_classes(p)
    assert table["gear"].density == 7800.0 and table["unknown"].fragile is True


def test_a_duplicate_row_is_refused_whichever_comes_first(tmp_path):
    p = tmp_path / "t.csv"
    for first, second in (("1", "0"), ("0", "1"), ("1", "1")):
        p.write_text("class,density_kg_m3,fill_factor,fragile\n"
                     f"vial,2500,0.24,{first}\nvial,2500,0.24,{second}\nunknown,1000,0.5,1\n",
                     encoding="utf-8")
        with pytest.raises(hosted.ConfigError, match="more than one row"):
            hosted.load_classes(p)


@pytest.mark.parametrize("name, ok", [
    ("gear", True), ("ball-bearing", True), ("m3-bolt", True), ("2x4", True), (" gear\t", True),
    ("Gear", False), ("oil_bottle", False), ("oil bottle", False), ('"gear"', False),
    ("-gear", False), ("gear-", False), ("ge--ar", False), ("", False), ("g\u00e9ar", False)])
def test_a_class_name_is_lower_case_letters_digits_and_single_hyphens(tmp_path, name, ok):
    p = tmp_path / "t.csv"
    p.write_text(f"class,density_kg_m3,fill_factor,fragile\n{name},7800,0.7,0\nunknown,1000,0.5,1\n",
                 encoding="utf-8")
    if ok:
        assert name.strip(" \t") in hosted.load_classes(p)
    else:
        with pytest.raises(hosted.ConfigError):
            hosted.load_classes(p)


def test_comments_blank_lines_and_a_bom_are_skipped_as_the_c_reader_skips_them(tmp_path):
    p = tmp_path / "t.csv"
    p.write_bytes(b"\xef\xbb\xbf\n  # indented comment\n\r\nclass,density_kg_m3,fill_factor,fragile\n"
                  b"# gear,1,1,1\n  \t\ngear,7800,0.7,0\nunknown,1000,0.5,1\n")
    assert set(hosted.load_classes(p)) == {"gear", "unknown"}


def test_a_comma_inside_quotes_still_splits_the_field_as_the_c_reader_splits_it(tmp_path):
    p = tmp_path / "t.csv"
    p.write_text('class,density_kg_m3,fill_factor,fragile,notes\ngear,7800,0.7,0,"a,b"\n'
                 "unknown,1000,0.5,1,x\n", encoding="utf-8")
    assert hosted.load_classes(p)["gear"].density == 7800.0     # the quote lives in the notes field
