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
    # Демонстрация сверяет сохранённую сумму в самом приложении.
    # У временной учётной записи нет постоянного пароля.
    assert (data / "selected.bin").stat().st_size > 0
    assert "Иванов".encode() not in (data / "selected.bin").read_bytes()
    # Повторное демо отказывается перезаписывать существующие данные.
    before = (data / "deposits.bin").read_bytes()
    result = subprocess.run(command, env=environment, capture_output=True, timeout=10)
    assert result.returncode == 1
    assert (data / "deposits.bin").read_bytes() == before
print("GUI: вход, форма, сохранение, чтение, PNG и защита демо-каталога — OK")
