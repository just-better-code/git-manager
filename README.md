# Git Manager 0.9.0

Git Manager — персональний Git-клієнт для Linux на основі [Gittyup](https://github.com/Murmele/Gittyup), який продовжує проєкт GitAhead. Він поєднує навігацію репозиторіями та гілками, зміни файлів, історію комітів, перегляд diff і Git Flow в одному робочому просторі Qt. Інтерфейс враховує сценарії SmartGit, але не заявляє повного паритету з ним.

Застосунок використовує C++17, Qt 6 і libgit2. Проєкт призначений для особистого використання; основне середовище розробки — Ubuntu 26.04 amd64, а пакування передбачено для Linux та macOS. Вихідний код зберігає ліцензію MIT upstream-проєкту; див. [LICENSE.md](LICENSE.md). Реалізацію версії 0.9.0 схвалено; решту роботи перенесено до наступних цілей у [беклозі](docs/BACKLOG.md).

Реалізація Git Manager на основі Gittyup повністю згенерована Codex.

## Можливості

- Перспективи Main і History з навігацією репозиторіями та гілками, станом файлів, графом комітів і панелями зі змінюваним розміром.
- Unified і side-by-side diff, фільтр файлів, stage/unstage (зокрема вибраних змін), Discard із підтвердженням та Index Editor.
- Діалог коміту з amend, Commit & Push і скасуванням останнього коміту.
- Основні операції Git: fetch, pull, push, merge, rebase, cherry-pick, stash і blame.
- Git Flow із конфігураціями Full і Light, власними префіксами гілок і remote, окремими діалогами Configure, Start, Integrate і Finish. Integrate пропонує merge або rebase; Finish — merge commit, squash або rebase. Fetch і видалення локальної/віддаленої гілки задаються явно. Після розв'язання конфліктів незавершену операцію можна продовжити або скасувати.
- Налаштовуваний toolbar, вбудований Conflict Solver та перевірки whitespace і довжини рядків.

Каталоги англійської та української мов доступні; наповнення українського перекладу відкладене, неперекладені рядки показуються англійською. Деталі — у [нотатках про локалізацію](docs/DEVELOPMENT.md).

## Встановлення

GitHub Actions налаштовано на створення пакетів для x86-64 та ARM64. Завантажуйте пакет для своєї системи й архітектури з [Releases](https://github.com/just-better-code/git-manager/releases) або з **Artifacts** відповідного [запуску CI](https://github.com/just-better-code/git-manager/actions/workflows/build.yml). Випуск публікується тільки після перевірки всіх восьми пакетів.

| Система | x86-64 | ARM64 |
| --- | --- | --- |
| Ubuntu 24.04 і сумісні системи | `*_amd64.deb` | `*_arm64.deb` |
| Fedora 43 | `*.x86_64.rpm` | `*.aarch64.rpm` |
| Linux (AppImage, базова ABI Ubuntu 24.04) | `*_x86_64.AppImage` | `*_aarch64.AppImage` |
| macOS | `*_x86_64.dmg` | `*_arm64.dmg` |

Ubuntu/Debian/Mint:

```sh
sudo apt install ./git-manager_0.9.23_amd64.deb
```

Fedora:

```sh
sudo dnf install ./git-manager-0.9.23-1.x86_64.rpm
```

AppImage (потрібен установлений Git 2.43+):

```sh
chmod +x git-manager_0.9.23_x86_64.AppImage
./git-manager_0.9.23_x86_64.AppImage
```

Якщо FUSE недоступний, можна запустити з `APPIMAGE_EXTRACT_AND_RUN=1`. AppImage містить Qt, але використовує системну ABI та графічні драйвери; сумісність зі старішими дистрибутивами не гарантується.

На macOS відкрийте `.dmg` та перетягніть **Git Manager.app** до Applications. Потрібен системний Git (або Command Line Tools). Пакет має ad-hoc підпис для особистого використання, без Apple Developer ID та нотаризації; Gatekeeper може показати попередження.

У кожен пакет включено рушій git-flow-next 2.1.0. Підставте фактичну версію й архітектуру завантаженого файла. Для Linux перевіряйте checksum через `sha256sum -c <package>.sha256`, для macOS — `shasum -a 256 -c <package>.sha256`.

## Збирання під Linux

Встановіть Git, CMake 3.19 або новішої версії, компілятор C++17, Python 3, пакети розробки Qt 6.4 або новішої версії, OpenSSL і libssh2. Для Debian або Ubuntu потрібні такі пакети:

```sh
sudo apt install build-essential cmake ninja-build pkg-config python3 \
  qt6-base-dev qt6-5compat-dev qt6-svg-dev qt6-tools-dev qt6-tools-dev-tools \
  libssl-dev libssh2-1-dev zlib1g-dev desktop-file-utils dpkg-dev
git submodule update --init --depth 1
bash scripts/setup-git-flow.sh
bash scripts/dev.sh configure
bash scripts/dev.sh build
```

Запустіть застосунок командою `bash scripts/dev.sh run /path/to/repository`. Щоб зібрати й перевірити Ubuntu-пакет, виконайте `bash scripts/dev.sh package 0.9.0`, а потім `bash scripts/dev.sh verify-package build/packages/<package>.deb`. Верифікатор перевіряє розпакований пакет і ярлик без встановлення. Деталі збирання та цільових перевірок наведені в [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

Workflow [GitHub Actions](https://github.com/just-better-code/git-manager/actions/workflows/build.yml) запускається на pull request, push до `main`, теги `v*` та вручну. Нативні середовища Ubuntu 24.04, Fedora 43 і macOS створюють пакети для обох архітектур, виконують цільові перевірки та публікують артефакти лише після перевірки запуску. Автоматична публікація релізів відбувається тільки з `main`. Поточний стан дивіться на сторінці workflow.

## Коротко про Git Flow

1. Відкрийте **Branch → Git Flow** і виберіть **Full** або **Light**. Налаштуйте для репозиторію назви гілок, префікси й remote.
2. Натисніть **Start Feature**, щоб створити topic-гілку. Виберіть базову гілку, тег або коміт і вкажіть, чи виконувати Fetch.
3. Використайте **Integrate**, щоб додати батьківську гілку до topic, вибравши merge або rebase та потребу у Fetch.
4. У **Finish Feature** виберіть merge commit, squash або rebase, перевірте повідомлення та вкажіть, чи видаляти локальну або віддалену гілку. Віддалена гілка видаляється після успішного локального завершення.
5. Якщо операція зупинилася через конфлікти, розв'яжіть їх, додайте файли до index, знову відкрийте Git Flow і натисніть **Continue**. **Abort** скасовує незавершену операцію. Finish і Continue не виконують автоматичного Push.

Докладніше про відновлення після помилок і крайові випадки читайте в [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md), про реалізовані сценарії та прогалини — у [docs/SMARTGIT-PARITY.md](docs/SMARTGIT-PARITY.md), а про відкриті задачі — у [docs/BACKLOG.md](docs/BACKLOG.md).

## Подяки

Git Manager створено на основі Gittyup, який продовжує GitAhead; авторство upstream і ліцензію MIT збережено. Набір іконок команд — [Lucide](https://lucide.dev/), що базується на [Feather](https://feathericons.com/). Повідомлення про ліцензії ISC і MIT збережені в [rsrc/lucide/LICENSE](rsrc/lucide/LICENSE) та пакеті Ubuntu. Іконки команд проєкту мають ліцензію MIT; див. [rsrc/commands](rsrc/commands/README.md).
