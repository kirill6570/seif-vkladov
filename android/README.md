# Сейф вкладов для Android

[Скачать подписанный APK](https://github.com/kirill6570/seif-vkladov/raw/refs/heads/main/web/public/downloads/Seif-Vkladov-Android.apk) · [Открыть сайт](https://157.22.206.116/)

Нужны Android 6.0 или новее и доступ к сети. Приложение открывает сайт в системном WebView. Для входа подходят те же учётные данные, что и в браузере. Вклады записываются в зашифрованные файлы на сервере. Настольная версия Linux хранит данные отдельно.

## Устройство приложения

[MainActivity.java](src/main/java/ru/korotkevich/seifvkladov/MainActivity.java) создаёт окно, обрабатывает переходы, повторную загрузку и ошибки соединения. Кнопка «В браузере» открывает страницу в системном браузере. В [манифесте](src/main/AndroidManifest.xml) запрошен только доступ к интернету.

Java-код и ресурсы восстановлены по опубликованному APK версии 1.0. В [каталоге загрузок](../web/public/downloads/) находится исходный подписанный установочный файл. При самостоятельной сборке байтовое содержимое будет отличаться. Закрытый ключ подписи в репозиторий не входит.

Контрольная сумма SHA-256 опубликованного APK

```text
fdc3af58f84d17eaa798069f448409cfc3261508aaf335191195d0ff08573fd3
```

## Сборка в Linux

Потребуются JDK 21, zip, Android SDK Platform 34 и Build Tools 34.0.0. Укажите в ANDROID_HOME путь к Android SDK и из корня проекта выполните

```bash
./android/build.sh
```

Результат сборки — `android/build/Seif-Vkladov-unsigned.apk`. Для установки собственной сборки подпишите её с помощью apksigner и своего ключа. Обновить уже установленное приложение можно только с подходящей подписью.

Для проверки подписи готового файла из корня проекта выполните

```bash
"$ANDROID_HOME/build-tools/34.0.0/apksigner" verify --verbose --print-certs \
    web/public/downloads/Seif-Vkladov-Android.apk
```
