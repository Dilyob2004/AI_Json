# AI_Json

Консольный клиент OpenAI Responses API на C++ и WinHTTP. Исходник рассчитан на
C++03, поэтому собирается старым MinGW, который обычно поставлялся с Code::Blocks.

## Сборка в Code::Blocks

Добавьте `main.cpp` в Console application и в **Project → Build options → Linker
settings** добавьте библиотеку `winhttp`. Или выполните:

```bat
g++ -std=gnu++98 -Wall -O2 main.cpp -o openai_client.exe -lwinhttp
```

Перед запуском задайте ключ в той же `cmd.exe`:

```bat
set OPENAI_API_KEY=sk-...
openai_client.exe
```

Запрос берётся из `input.txt`, ответ сохраняется в `output.txt`. Ключ в исходник
не помещайте.

## Поддержка Windows

Программа использует системный WinHTTP и требует от ОС TLS 1.2. На Windows 7 SP1
нужны актуальные обновления TLS/корневых сертификатов; на Windows XP и на
необновлённой Windows 7 подключение к современному `api.openai.com` невозможно
без внешней TLS-библиотеки (например, OpenSSL) или HTTPS-прокси. Это ограничение
безопасности ОС, а не Code::Blocks.

## Резервный вариант WinINet

`main2.cpp` использует `wininet.h`, который часто есть даже в очень старых
комплектах MinGW. Он собирается отдельно:

```bat
g++ -std=gnu++98 -Wall -O2 main2.cpp -o openai_wininet.exe -lwininet
```

WinINet и WinHTTP используют TLS Windows, поэтому этот вариант не добавляет TLS
1.2 в Windows XP — он только устраняет зависимость от `winhttp.h`.
