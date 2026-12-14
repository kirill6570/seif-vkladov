"""Проверка меню с автоматически созданным номером во временной базе."""
from pathlib import Path
import re
import secrets
import subprocess
import tempfile

binary = Path(__file__).resolve().parents[1] / 'build/bankvault'
login = 'Тестов Антон Иванович'
password = 'A1' + secrets.token_hex(6)


def run(directory, answers):
    result = subprocess.run([str(binary)], input='\n'.join(answers) + '\n',
                            text=True, capture_output=True, cwd=directory,
                            check=True, timeout=20)
    assert 'Ошибка:' not in result.stdout
    assert 'Работа завершена.' in result.stdout
    return result.stdout


with tempfile.TemporaryDirectory() as folder:
    first = run(folder, [
        login, password, login, password[::-1], login, password,
        '99', '1', '2', '3', login, '1', '2026-11-20',
        '10000000', '20000', '1000', '12', 'да', '2', '0'
    ])
    assert 'Неверный логин или пароль' in first
    assert 'Введите целое число от 1 до 2500' in first
    assert 'Вклад добавлен.' in first
    numbers = re.findall(r'(\d{20}) \| ' + re.escape(login), first)
    assert len(numbers) == 1
    account = numbers[0]
    other = 'Волков Илья Олегович'
    second = run(folder, [
        login, password, '4', account, '5', account, other, '5', '2026-11-20',
        '10000000', '1000', '12', 'да', '9', '2', '10', account,
        '7', '8000000', '8', login, password, '6', account, 'да', '2', '0'
    ])
    for expected in [account + ' | ' + other, 'Вклад изменён.', '10000.00 руб.',
                     'Отобрано записей: 1', 'Вклад удалён.', 'Записей: 0']:
        assert expected in second, expected
    assert re.search(r'АБ-522 \| \d{2}\.\d{2}\.\d{4}', second)
    assert 'Записей: 0' in run(folder, [login, password, '2', '0'])
print('Консольная проверка пройдена.')
