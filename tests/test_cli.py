"""End-to-end tests. All mutable data and output stay under this project's build/."""
import argparse
import csv
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "build/test-work"
FIXTURE = ROOT / "tests/fixtures/pump"
EXE = None


def run(*args):
    return subprocess.run([str(EXE), *map(str, args)], cwd=ROOT, encoding="utf-8",
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)


class CliTests(unittest.TestCase):
    def setUp(self):
        WORK.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="case-", dir=WORK)
        self.work = Path(self.temp.name).resolve()
        assert self.work.is_relative_to(WORK.resolve())
        self.data = self.work / "data"
        shutil.copytree(FIXTURE, self.data)
        self.out = self.work / "out"

    def tearDown(self):
        assert self.work.is_relative_to(WORK.resolve())
        self.temp.cleanup()

    def read(self, name):
        with (self.data / f"{name}.csv").open(encoding="utf-8", newline="") as f:
            reader = csv.DictReader(f)
            return reader.fieldnames, list(reader)

    def write(self, name, header, rows):
        with (self.data / f"{name}.csv").open("w", encoding="utf-8", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=header, lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)

    def mutate(self, name, field, value, row=0):
        header, rows = self.read(name)
        rows[row][field] = value
        self.write(name, header, rows)

    def generate(self, *options):
        return run("--input", self.data, "--output", self.out, "--encoding", "utf-8", *options)

    def fails(self, result, code, status=1):
        self.assertEqual(result.returncode, status, result.stdout + result.stderr)
        self.assertIn(f"[{code}]", result.stderr)
        self.assertFalse(self.out.exists(), "invalid input wrote an output directory")

    def test_valid_pump_dot_generation(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertEqual({p.name for p in self.out.iterdir()},
                         {"system_connections.dot", "requirements_scope_logic.dot"})
        for name in ["system_connections", "requirements_scope_logic"]:
            dot = (self.out / f"{name}.dot").read_text(encoding="utf-8")
            self.assertTrue(dot.startswith(f'digraph "{name}" {{\n'))
            self.assertTrue(dot.endswith("}\n"))

    def test_generation_is_deterministic_and_preserves_inputs(self):
        before = {p.name: p.read_bytes() for p in self.data.iterdir()}
        self.assertEqual(self.generate().returncode, 0)
        first = {p.name: p.read_bytes() for p in self.out.iterdir()}
        self.assertEqual(self.generate().returncode, 0)
        self.assertEqual(first, {p.name: p.read_bytes() for p in self.out.iterdir()})
        self.assertEqual(before, {p.name: p.read_bytes() for p in self.data.iterdir()})

    def test_parameter_variable_and_interface_notes_preserved(self):
        self.mutate("parameters", "备注", "参数原始备注")
        self.mutate("variables", "备注", "变量原始备注")
        self.mutate("interfaces", "备注", "接口原始备注")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        overview = (self.out / "system_connections.dot").read_text(encoding="utf-8")
        requirements = (self.out / "requirements_scope_logic.dot").read_text(encoding="utf-8")
        self.assertIn("接口原始备注", overview)
        self.assertIn("参数原始备注", requirements)
        self.assertIn("变量原始备注", requirements)

    def test_bad_data_keeps_existing_output(self):
        self.assertEqual(self.generate().returncode, 0)
        before = {p.name: p.read_bytes() for p in self.out.iterdir()}
        self.mutate("requirements", "表达式", "q_flow<=")
        result = self.generate()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[REF002]", result.stderr)
        self.assertEqual(before, {p.name: p.read_bytes() for p in self.out.iterdir()})

    def test_standalone_runtime_without_compiler_on_path(self):
        environment = os.environ.copy()
        if os.name == "nt":
            environment["PATH"] = str(Path(os.environ.get("SystemRoot", "C:/Windows")) / "System32")
        else:
            empty_path = self.work / "empty-path"
            empty_path.mkdir()
            environment["PATH"] = str(empty_path)
        result = subprocess.run([str(EXE), "--input", str(self.data), "--output", str(self.out),
                                 "--encoding", "utf-8"], cwd=ROOT, env=environment, encoding="utf-8",
                                capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((self.out / "system_connections.dot").is_file())

    def test_missing_header(self):
        header, rows = self.read("parameters")
        header.remove("参数名称")
        for row in rows:
            del row["参数名称"]
        self.write("parameters", header, rows)
        self.fails(self.generate(), "DATA003")

    def test_duplicate_header(self):
        path = self.data / "variables.csv"
        path.write_text(path.read_text(encoding="utf-8").replace("变量名称", "变量编号", 1), encoding="utf-8")
        self.fails(self.generate(), "DATA002")

    def test_csv_syntax_and_columns(self):
        path = self.data / "interfaces.csv"
        original = path.read_bytes()
        for malformed, code in [(b'"unclosed', "CSV002"), (b"a,b\n1\n", "CSV006")]:
            with self.subTest(code=code):
                path.write_bytes(malformed)
                self.fails(self.generate(), code)
                path.write_bytes(original)

    def test_duplicate_ids_and_names(self):
        for table, field, value, row, code in [
            ("parameters", "参数编号", "1", 1, "DATA006"),
            ("variables", "变量名称", "q_flow", 1, "DATA006"),
            ("requirements", "需求名称", "流量限制", 1, "DATA006"),
            ("parameters", "参数名称", "q_flow", 0, "VAL012"),
            ("parameters", "参数名称", "bad-name", 0, "VAL008"),
        ]:
            with self.subTest(table=table, field=field, code=code):
                original = (self.data / f"{table}.csv").read_bytes()
                self.mutate(table, field, value, row)
                self.fails(self.generate(), code)
                (self.data / f"{table}.csv").write_bytes(original)

    def test_required_fields(self):
        for table, field in [("requirements", "需求解释"), ("variables", "中文含义"),
                             ("requirements", "表达式")]:
            with self.subTest(field=field):
                original = (self.data / f"{table}.csv").read_bytes()
                self.mutate(table, field, "")
                self.fails(self.generate(), "VAL008")
                (self.data / f"{table}.csv").write_bytes(original)

    def test_unknown_dictionary_codes(self):
        for field in ("功能编号", "sys"):
            with self.subTest(field=field):
                original = (self.data / "requirements.csv").read_bytes()
                self.mutate("requirements", field, "missing")
                self.fails(self.generate(), "VAL002")
                (self.data / "requirements.csv").write_bytes(original)

    def test_missing_scope_generates_current_dataset_graph(self):
        self.mutate("requirements", "sys", "")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        dot = (self.out / "requirements_current.dot").read_text(encoding="utf-8")
        self.assertIn("当前数据集：需求、参数与变量关系", dot)

    def test_interface_references_and_labels(self):
        for field, value, code in [("发送方", "missing", "VAL001"), ("接收方", "missing", "VAL001"),
                ("变量名称", "missing", "VAL003"), ("变量含义", "", "VAL008"),
                ("变量含义", "  ", "VAL008")]:
            with self.subTest(field=field, value=value):
                original = (self.data / "interfaces.csv").read_bytes()
                self.mutate("interfaces", field, value)
                self.fails(self.generate(), code)
                (self.data / "interfaces.csv").write_bytes(original)
        self.mutate("interfaces", "变量含义", "接口显示文字")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        dot = (self.out / "system_connections.dot").read_text(encoding="utf-8")
        self.assertIn(r'"system:source" -> "system:logic" [label="接口显示文字\n工作档位"', dot)

    def test_shape_and_type_for_expression_indexing(self):
        for field, value, row, code in [
            ("数组形状", "2x3", 1, "VAL009"),
            ("数据类型", "decimal", 0, "VAL010"),
        ]:
            with self.subTest(field=field, value=value):
                original = (self.data / "parameters.csv").read_bytes()
                self.mutate("parameters", field, value, row)
                self.fails(self.generate(), code)
                (self.data / "parameters.csv").write_bytes(original)

    def test_nonconsecutive_ids_and_display_only_defaults(self):
        self.mutate("variables", "变量编号", "7")
        self.mutate("parameters", "允许下限", "300")
        self.mutate("parameters", "默认值", "201")
        self.mutate("parameters", "默认值", "[1,2]", 1)
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        dot = (self.out / "requirements_scope_logic.dot").read_text(encoding="utf-8")
        self.assertIn('"variable:7" -> "requirement:1"', dot)
        self.assertIn("flow_ceiling (201)", dot)
        self.assertIn("speed_limits ([1,2])", dot)

    def test_extra_business_metadata_does_not_change_dot(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        original = {path.name: path.read_bytes() for path in self.out.glob("*.dot")}
        self.out = self.work / "out-metadata"
        for table, field, value in [
            ("interfaces", "单位", "m"), ("interfaces", "数据类型", "bogus"),
            ("interfaces", "数组形状", "bogus"), ("variables", "数值上限", "bogus"),
            ("requirements", "关键度", "missing"), ("requirements", "需求来源", "missing"),
            ("requirements", "关联变量", "wrong wrong"), ("requirements", "关联参数", ""),
        ]:
            self.mutate(table, field, value)
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertEqual(original, {path.name: path.read_bytes() for path in self.out.glob("*.dot")})

        self.out = self.work / "out-optional"
        for table, omitted in [
            ("variables", {"单位", "数值下限", "数值上限"}),
            ("parameters", {"单位", "允许下限", "允许上限"}),
            ("interfaces", {"单位", "数组形状", "数据类型"}),
            ("requirements", {"关键度", "需求来源", "关联变量", "关联参数"}),
        ]:
            header, rows = self.read(table)
            for row in rows:
                for field in omitted:
                    del row[field]
            self.write(table, [field for field in header if field not in omitted], rows)
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertEqual(original, {path.name: path.read_bytes() for path in self.out.glob("*.dot")})

    def test_expression_errors(self):
        for expression, code in [
            ("q_flow<=", "REF002"),
            ("q_flow % 2 < flow_ceiling", "REF002"), ("q_flow <= 1e999", "REF002"),
            ("q_flow <= 1e-999", "REF002"),
            ("q_flow <= 1e+", "REF002"), ("q_flow<flow_ceiling extra", "REF002"),
            ("q_flow[1]<=flow_ceiling", "REF004"), ("q_flow<=speed_limits", "REF004"),
            ("q_flow<=speed_limits(0)", "REF004"), ("q_flow<=speed_limits(4)", "REF004"),
            ("q_flow<=speed_limits(1+3)", "REF004"), ("q_flow<=speed_limits(1/0)", "REF004"),
            ("q_flow<=speed_limits(-1)", "REF004"), ("q_flow<=speed_limits(1.5)", "REF004"),
            ("q_flow<=speed_limits(q_flow)", "REF004"), ("mystery(q_flow)", "REF001"),
            ("q_flow<=mystery[1]", "REF001"), ("q_flow<=speed_limits(missing_index)", "REF001"),
            ("(" * 260 + "q_flow" + ")" * 260, "REF002"),
        ]:
            with self.subTest(expression=expression[:60]):
                original = (self.data / "requirements.csv").read_bytes()
                self.mutate("requirements", "表达式", expression)
                self.fails(self.generate(), code)
                (self.data / "requirements.csv").write_bytes(original)

    def test_supported_operators_and_indexing(self):
        for expression, variables, parameters in [
            ("abs(-q_flow+2.0e-2)*1/(2+1)<=flow_ceiling && true || false", "q_flow", "flow_ceiling"),
            ("cmd_speed<=speed_limits[phase] && alarm!=0", "cmd_speed phase alarm", "speed_limits"),
            ("cmd_speed<=speed_limits[(1+3)/2]", "cmd_speed", "speed_limits"),
            ("+q_flow>=-2 && q_flow>0 && q_flow==q_flow", "q_flow", ""),
        ]:
            with self.subTest(expression=expression):
                self.mutate("requirements", "表达式", expression)
                self.mutate("requirements", "关联变量", variables)
                self.mutate("requirements", "关联参数", parameters)
                result = self.generate()
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_dependency_errors(self):
        for expression, code in [("R0", "REF001"), ("R999", "VAL003"),
                                 ("R1", "VAL004"), ("R3", "VAL005")]:
            with self.subTest(expression=expression):
                original = (self.data / "requirements.csv").read_bytes()
                self.mutate("requirements", "表达式", expression)
                self.mutate("requirements", "关联变量", "")
                self.mutate("requirements", "关联参数", "")
                self.fails(self.generate(), code)
                (self.data / "requirements.csv").write_bytes(original)

    def test_unknown_names_are_silently_skipped_when_building_edges(self):
        path = self.out / "requirements_scope_logic.dot"
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        original_edges = [line for line in path.read_text(encoding="utf-8").splitlines() if " -> " in line]
        self.mutate("requirements", "表达式", "READY && q_flow<=flow_ceiling && misspelled")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        dot = path.read_text(encoding="utf-8")
        self.assertIn("READY &amp;&amp; q_flow&lt;=flow_ceiling &amp;&amp; misspelled", dot)
        self.assertIn("原文包含 &lt; &amp; &gt; 和 &quot;引号&quot;，保留全部文字", dot)
        self.assertEqual(dot.count("READY"), 1)
        self.assertEqual(dot.count("misspelled"), 1)
        self.assertEqual([line for line in dot.splitlines() if " -> " in line], original_edges)

    def test_auto_encoding_generates_readable_dot(self):
        originals = {path.name: path.read_text(encoding="utf-8") for path in self.data.glob("*.csv")}
        for selected in ["utf-8", "gbk", "mixed"]:
            with self.subTest(encoding=selected):
                for name, content in originals.items():
                    encoding = "gbk" if selected == "gbk" or (selected == "mixed" and name == "variables.csv") else "utf-8"
                    (self.data / name).write_bytes(content.encode(encoding))
                result = run("--input", self.data, "--output", self.out)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, "")
                dot = (self.out / "requirements_scope_logic.dot").read_text(encoding="utf-8")
                self.assertIn("流量上限", dot)
                self.assertIn("流量", dot)

    def test_md_ambiguity_requires_explicit_spec(self):
        (self.data / "other.md").write_text("# another file", encoding="utf-8")
        self.fails(self.generate(), "SPEC001")
        result = self.generate("--spec", "plant.md")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_md_table_errors(self):
        spec = self.data / "plant.md"
        original = spec.read_text(encoding="utf-8")
        for changed, code in [
            (original.replace("<!-- reqviz:node -->", "<!-- reqviz:other -->"), "VAL001"),
            (original.replace("|---|---|---|", "|--|---|---|"), "SPEC003"),
            (original.replace("| 编码 | 设备 | 含义 |\n|---|---|---|", "| 编码 |\n|---|"), "SPEC003"),
            (original + "\n" + original, "SPEC004"),
            (original.replace("| source | SENS | 传感器单元 |", "| source | SENS | |"), "SPEC005"),
        ]:
            with self.subTest(code=code):
                spec.write_text(changed, encoding="utf-8")
                self.fails(self.generate(), code)
                spec.write_text(original, encoding="utf-8")

    def test_encoding_and_missing_files(self):
        path = self.data / "variables.csv"
        original = path.read_bytes()
        path.write_bytes(b"\xed\xa0\x80")
        self.fails(self.generate(), "TXT002")
        path.write_bytes(b"\x81")
        result = run("--input", self.data, "--output", self.out, "--encoding", "gbk")
        self.fails(result, "TXT002")
        path.write_bytes(original)
        path.rename(self.data / "variables.saved")
        self.fails(self.generate(), "VAL003")

    def test_utf8_bom_reordered_headers_and_unicode_paths(self):
        for name in ["requirements", "variables", "parameters", "interfaces"]:
            header, rows = self.read(name)
            self.write(name, list(reversed(header)), rows)
            path = self.data / f"{name}.csv"
            path.write_bytes(b"\xef\xbb\xbf" + path.read_bytes())
        renamed = self.work / "含空格 数据"
        self.data.rename(renamed)
        self.data = renamed
        self.out = self.work / "图 输出 & 结果"
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertTrue((self.out / "requirements_scope_logic.dot").is_file())

    def test_valid_quoted_multiline_csv_note(self):
        note = '原样保留 "引号", 逗号\n第二行 & <文字>'
        self.mutate("requirements", "备注", note)
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        dot = (self.out / "requirements_scope_logic.dot").read_text(encoding="utf-8")
        self.assertIn("原样保留 &quot;引号&quot;, 逗号", dot)
        self.assertIn('<BR ALIGN="LEFT"/>第二行 &amp; &lt;文字&gt;', dot)

    def test_output_overlap(self):
        for output in [self.data, self.work, self.data / "generated"]:
            with self.subTest(output=output):
                result = run("--input", self.data, "--output", output, "--encoding", "utf-8")
                self.fails(result, "OUT001")
        self.assertFalse(any(self.data.glob("*.dot")))

    def test_relative_paths_dot_segments_and_nested_output(self):
        relative_work = os.path.relpath(self.work, ROOT)
        relative_input = os.path.join(relative_work, "data")
        relative_output = os.path.join(relative_work, "out", "a", "b", "..", "c")
        self.out = self.work / "out" / "a" / "c"
        result = run("--input", relative_input, "--output", relative_output,
                     "--spec", "plant.md", "--encoding", "utf-8")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertTrue((self.out / "system_connections.dot").is_file())

    def test_md_discovery_and_recursive_directory_creation(self):
        (self.data / "plant.md").rename(self.data / "plant.MD")
        (self.data / "fake.md").mkdir()
        (self.data / "nested").mkdir()
        (self.data / "nested" / "other.md").write_text("# ignored", encoding="utf-8")
        (self.data / ".md").write_text("# hidden", encoding="utf-8")
        self.out = self.out / "one" / "two" / "three"
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertTrue((self.out / "requirements_scope_logic.dot").is_file())

    def test_absolute_spec_outside_input(self):
        spec = self.work / "外部 规范.md"
        shutil.copyfile(self.data / "plant.md", spec)
        (self.data / "plant.md").unlink()
        result = self.generate("--spec", spec)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")

    def test_positive_integer_compatibility(self):
        original = (self.data / "parameters.csv").read_bytes()
        for value in ["0", "-1", "+1", "2147483648", "1x"]:
            with self.subTest(value=value):
                self.mutate("parameters", "参数编号", value)
                self.fails(self.generate(), "DATA005")
                (self.data / "parameters.csv").write_bytes(original)
        self.mutate("parameters", "参数编号", "01")
        self.assertEqual(self.generate().returncode, 0)

    def test_output_creation_and_write_failures(self):
        blocker = self.work / "blocked"
        blocker.write_text("not a directory", encoding="utf-8")
        self.out = blocker / "child"
        self.assertIn("[DOT001]", self.generate().stderr)
        self.out = self.work / "write-failure"
        self.out.mkdir()
        (self.out / "system_connections.dot").mkdir()
        result = self.generate()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[DOT002]", result.stderr)

    def test_linked_output_overlap(self):
        junction = self.work / "linked-input"
        if os.name == "nt":
            created = subprocess.run(["cmd", "/c", "mklink", "/J", str(junction), str(self.data)],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=10)
            self.assertEqual(created.returncode, 0, created.stderr)
        else:
            junction.symlink_to(self.data, target_is_directory=True)
        result = run("--input", self.data, "--output", junction / "new" / "deep", "--encoding", "utf-8")
        self.fails(result, "OUT001")
        self.assertFalse((junction / "new").exists())

    def test_invalid_cli(self):
        generation = ["--input", self.data, "--output", self.out]
        for args in [[], ["--unknown"], ["--input", self.data], ["--output", self.out],
                     ["--inspect-data", self.data], [*generation, "--warnings-as-errors"],
                     [*generation, "--encoding", "guess"], [*generation, "--symbol", "READY"]]:
            with self.subTest(args=args):
                self.assertEqual(run(*args).returncode, 2)
        self.assertFalse(self.out.exists())
        help_result = run("--help")
        self.assertEqual(help_result.returncode, 0, help_result.stderr)
        self.assertIn("--input", help_result.stdout)
        self.assertNotIn("--inspect-data", help_result.stdout)
        self.assertNotIn("--warnings-as-errors", help_result.stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--exe", required=True)
    options, rest = parser.parse_known_args()
    EXE = Path(options.exe).resolve()
    unittest.main(argv=[__file__, *rest], verbosity=2)
