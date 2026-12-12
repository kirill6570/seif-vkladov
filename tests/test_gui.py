"""Проверка настоящих окон GUI в отдельной временной базе, без данных пользователя."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
environment = dict(os.environ, GDK_BACKEND="x11")
with tempfile.TemporaryDirectory(prefix="bankvault-gui-test-") as temporary:
    folder = Path(temporary)
    data = folder / "data"
    screens = folder / "screens"
    command = [str(root / "build/bankvault_gui"), "--demo", str(data), str(screens)]
    subprocess.run(command, env=environment, check=True, timeout=30)
    for name in ["01-login.png", "02-form.png", "03-deposits.png"]:
        assert (screens / name).read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    encrypted = (data / "deposits.bin").read_bytes()
    assert b"00000000000000000001" not in encrypted
    assert "Иванов".encode() not in encrypted
    # Консольное ядро повторно открывает созданный графической формой файл.
    result = subprocess.run([str(root / "build/bankvault")], cwd=folder,
                            input="student\nDemoCourse2026\n2\n0\n", text=True,
                            capture_output=True, timeout=15, check=True)
    assert "Иванов Иван Иванович" in result.stdout
    assert "100000.00" in result.stdout
    # Повторное демо отказывается перезаписывать существующие данные.
    before = (data / "deposits.bin").read_bytes()
    result = subprocess.run(command, env=environment, capture_output=True, timeout=10)
    assert result.returncode == 1
    assert (data / "deposits.bin").read_bytes() == before
print("GUI: вход, форма, сохранение, чтение, PNG и защита демо-каталога — OK")
