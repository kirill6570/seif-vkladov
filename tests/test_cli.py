"""Контроль именованных команд меню на отдельной временной базе."""
from pathlib import Path
import re
import subprocess
import tempfile

binary = Path(__file__).resolve().parents[1] / 'build/bankvault'
account = '00000000000000000001'
with tempfile.TemporaryDirectory() as directory:
    answers = [
        'student', 'test-password-2026', 'student', 'wrong',
        'student', 'test-password-2026', '99', '1', '2', '3',
        account, 'Тестовый Вкладчик', 'Учебный', '2026-11-20',
        '10000000', '1000', '12', 'да', '4', account, '5', account,
        'Обновлённый Вкладчик', 'Учебный', '2026-11-20',
        '10000000', '1000', '12', 'да', '9', '2', '10', account,
        '7', '8000000', '8', 'student', 'test-password-2026',
        '6', account, 'да', '2', '0'
    ]
    result = subprocess.run([str(binary)], input='\n'.join(answers) + '\n',
                            text=True, capture_output=True, cwd=directory, timeout=20)
    assert result.returncode == 0, result.stderr
    for expected in ['Неверный логин или пароль', 'Введите целое число',
                     'Вклад добавлен.', 'Вклад изменён.', '10000.00 руб.',
                     'Отобрано записей: 1', 'Вклад удалён.', 'Записей: 0',
                     'Работа завершена.']:
        assert expected in result.stdout, expected
    assert re.search(r'АБ-522 \| \d{2}\.\d{2}\.\d{4}', result.stdout)
    assert 'Ошибка:' not in result.stdout, result.stdout
print('PASS: именованное меню, неверный вход, ввод, CRUD, поиск, сортировка, второй файл, доход и формат даты.')
