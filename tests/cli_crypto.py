#!/usr/bin/env python3
"""Integration tests for retiretier-cli encrypted plan support."""
import json
import os
import stat
import subprocess
import sys
import tempfile


def run_cli(cli, args, env=None):
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    return subprocess.run(
        [cli] + args,
        capture_output=True,
        text=True,
        env=merged_env,
        check=False,
    )


def main():
    cli = sys.argv[1]
    src_dir = sys.argv[2]
    rules_dir = os.path.join(src_dir, "rules")
    sample_plan = os.path.join(src_dir, "docs", "example-compare.json")

    secret_pass = "synthetic-cli-passphrase-example-com-7391"
    new_pass = "rotated-cli-passphrase-example-com-8842"
    wrong_pass = "wrong-cli-passphrase-example-com-0000"

    with tempfile.TemporaryDirectory(prefix="retiretier-cli-crypto-") as tmp:
        enc_path = os.path.join(tmp, "plan.rtplan")
        dec_path = os.path.join(tmp, "decrypted.json")
        pass_file = os.path.join(tmp, "pass.txt")
        new_pass_file = os.path.join(tmp, "new_pass.txt")
        wrong_pass_file = os.path.join(tmp, "wrong_pass.txt")

        with open(pass_file, "w", encoding="utf-8") as f:
            f.write(secret_pass + "\n")
        with open(new_pass_file, "w", encoding="utf-8") as f:
            f.write(new_pass + "\n")
        with open(wrong_pass_file, "w", encoding="utf-8") as f:
            f.write(wrong_pass + "\n")

        # 1. Encrypt using --passphrase-file and interactive KDF (fast for CI)
        r = run_cli(cli, ["encrypt", sample_plan, "-o", enc_path, "--kdf", "interactive", "--passphrase-file", pass_file])
        assert r.returncode == 0, f"encrypt failed: {r.stderr}"
        assert os.path.isfile(enc_path)
        if os.name == "posix":
            mode = stat.S_IMODE(os.stat(enc_path).st_mode)
            assert mode == 0o600, f"expected 0600 permissions, got {oct(mode)}"
        with open(enc_path, "r", encoding="utf-8") as f:
            env_doc = json.load(f)
        assert env_doc["format"] == "retiretier-encrypted-plan"
        assert env_doc["version"] == 1
        assert env_doc["kdf"]["algorithm"] == "argon2id13"
        assert env_doc["cipher"]["algorithm"] == "xchacha20poly1305_ietf"

        # 2. Run plan --json on plain vs encrypted (--passphrase-file): identical output
        r_plain = run_cli(cli, ["plan", rules_dir, sample_plan, "--json"])
        assert r_plain.returncode == 0, f"plain plan failed: {r_plain.stderr}"
        r_enc = run_cli(cli, ["plan", rules_dir, enc_path, "--json", "--passphrase-file", pass_file])
        assert r_enc.returncode == 0, f"encrypted plan failed: {r_enc.stderr}"
        assert r_enc.stdout == r_plain.stdout, "encrypted plan output differed from plain plan"

        # 3. Run compare --json on encrypted plan via --passphrase-env
        r_cmp_plain = run_cli(cli, ["compare", rules_dir, sample_plan, "--json"])
        assert r_cmp_plain.returncode == 0, f"plain compare failed: {r_cmp_plain.stderr}"
        r_cmp_enc = run_cli(
            cli,
            ["compare", rules_dir, enc_path, "--json", "--passphrase-env", "RT_TEST_PASS"],
            env={"RT_TEST_PASS": secret_pass},
        )
        assert r_cmp_enc.returncode == 0, f"encrypted compare failed: {r_cmp_enc.stderr}"
        assert r_cmp_enc.stdout == r_cmp_plain.stdout

        # 4. Wrong passphrase fails cleanly and never leaks the passphrase or plan content
        r_wrong = run_cli(cli, ["plan", rules_dir, enc_path, "--passphrase-file", wrong_pass_file])
        assert r_wrong.returncode != 0
        assert "incorrect passphrase" in r_wrong.stderr.lower()
        assert secret_pass not in r_wrong.stderr
        assert wrong_pass not in r_wrong.stderr
        assert secret_pass not in r_wrong.stdout
        assert wrong_pass not in r_wrong.stdout

        # 5. Missing passphrase on non-TTY stdin fails with helpful message
        r_nopass = run_cli(cli, ["plan", rules_dir, enc_path])
        assert r_nopass.returncode != 0
        assert "--passphrase-file" in r_nopass.stderr

        # 6. Rotate passphrase with passwd
        r_pw = run_cli(
            cli,
            [
                "passwd",
                enc_path,
                "--kdf",
                "interactive",
                "--passphrase-file",
                pass_file,
                "--new-passphrase-file",
                new_pass_file,
            ],
        )
        assert r_pw.returncode == 0, f"passwd failed: {r_pw.stderr}"

        # Old passphrase now rejected; new passphrase works
        r_old = run_cli(cli, ["plan", rules_dir, enc_path, "--passphrase-file", pass_file])
        assert r_old.returncode != 0
        r_new = run_cli(cli, ["plan", rules_dir, enc_path, "--json", "--passphrase-file", new_pass_file])
        assert r_new.returncode == 0, f"plan after passwd failed: {r_new.stderr}"
        assert r_new.stdout == r_plain.stdout

        # 7. Decrypt to a plain JSON file and verify byte-for-byte match
        r_dec = run_cli(cli, ["decrypt", enc_path, "-o", dec_path, "--passphrase-file", new_pass_file])
        assert r_dec.returncode == 0, f"decrypt failed: {r_dec.stderr}"
        with open(sample_plan, "rb") as f1, open(dec_path, "rb") as f2:
            assert f1.read() == f2.read()


        # 8. privacy-status reports offline-by-default and encrypted_only_exports=false
        r_priv = run_cli(cli, ["privacy-status", "--json"])
        assert r_priv.returncode == 0, f"privacy-status failed: {r_priv.stderr}"
        priv_doc = json.loads(r_priv.stdout)
        assert priv_doc["allow_update_checks"] is False
        assert priv_doc["allow_rules_update_checks"] is False
        assert priv_doc["fully_offline"] is True
        assert priv_doc["encrypted_only_exports"] is False
        assert isinstance(priv_doc["keychain_backend"], str) and len(priv_doc["keychain_backend"]) > 0

        # 9. Encrypted backup from encrypted plan (mode 0600, decryptable)
        backup_path = os.path.join(tmp, "backup.rtplan")
        r_bak = run_cli(
            cli,
            [
                "backup",
                enc_path,
                "-o",
                backup_path,
                "--kdf",
                "interactive",
                "--passphrase-file",
                new_pass_file,
                "--backup-passphrase-file",
                pass_file,
            ],
        )
        assert r_bak.returncode == 0, f"backup failed: {r_bak.stderr}"
        if os.name == "posix":
            mode = stat.S_IMODE(os.stat(backup_path).st_mode)
            assert mode == 0o600, f"expected 0600 on backup, got {oct(mode)}"
        r_bak_run = run_cli(cli, ["plan", rules_dir, backup_path, "--json", "--passphrase-file", pass_file])
        assert r_bak_run.returncode == 0, f"running backup plan failed: {r_bak_run.stderr}"
        assert r_bak_run.stdout == r_plain.stdout

        # 10. --encrypted-only blocks unencrypted report and decrypt, permits --encrypt-output
        plain_rep = os.path.join(tmp, "report.html")
        enc_rep = os.path.join(tmp, "report.html.enc")
        dec_rep = os.path.join(tmp, "report-decrypted.html")
        r_rep_blocked = run_cli(
            cli, ["report", rules_dir, sample_plan, "-o", plain_rep, "--encrypted-only"]
        )
        assert r_rep_blocked.returncode != 0
        assert "encrypted-only" in r_rep_blocked.stderr.lower()
        assert not os.path.exists(plain_rep)

        r_dec_blocked = run_cli(
            cli, ["decrypt", enc_path, "-o", dec_path, "--encrypted-only", "--passphrase-file", new_pass_file]
        )
        assert r_dec_blocked.returncode != 0
        assert "encrypted-only" in r_dec_blocked.stderr.lower()

        r_rep_enc = run_cli(
            cli,
            [
                "report",
                rules_dir,
                enc_path,
                "-o",
                enc_rep,
                "--encrypted-only",
                "--encrypt-output",
                "--kdf",
                "interactive",
                "--passphrase-file",
                new_pass_file,
            ],
        )
        assert r_rep_enc.returncode == 0, f"encrypted report failed: {r_rep_enc.stderr}"
        if os.name == "posix":
            mode = stat.S_IMODE(os.stat(enc_rep).st_mode)
            assert mode == 0o600, f"expected 0600 on encrypted report, got {oct(mode)}"
        with open(enc_rep, "r", encoding="utf-8") as f:
            rep_env = json.load(f)
        assert rep_env["format"] == "retiretier-encrypted-export"
        assert rep_env["content_type"] == "text/html"

        r_dec_exp = run_cli(
            cli, ["decrypt-export", enc_rep, "-o", dec_rep, "--passphrase-file", new_pass_file]
        )
        assert r_dec_exp.returncode == 0, f"decrypt-export failed: {r_dec_exp.stderr}"
        with open(dec_rep, "r", encoding="utf-8") as f:
            html_out = f.read()
        assert "<!doctype html>" in html_out.lower() or "<html" in html_out.lower()

        # 11. keychain status works cleanly
        r_kc = run_cli(cli, ["keychain", "status"])
        assert r_kc.returncode == 0, f"keychain status failed: {r_kc.stderr}"
        assert "backend:" in r_kc.stdout

    print("cli_crypto.py: all assertions passed")


if __name__ == "__main__":
    main()
