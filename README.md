# Git Manager 0.9.0

Git Manager — персональний Git-клієнт для Linux на основі [Gittyup](https://github.com/Murmele/Gittyup), який продовжує проєкт GitAhead. Він поєднує навігацію репозиторіями та гілками, зміни файлів, історію комітів, перегляд diff і Git Flow в одному робочому просторі Qt. Інтерфейс враховує сценарії SmartGit, але не заявляє повного паритету з ним.

Застосунок використовує C++17, Qt 6 і libgit2. Проєкт призначений для особистого використання на Ubuntu 26.04 amd64. Вихідний код зберігає ліцензію MIT upstream-проєкту; див. [LICENSE.md](LICENSE.md). Реалізацію версії 0.9.0 схвалено; решту роботи перенесено до наступних цілей у [беклозі](docs/BACKLOG.md).

Реалізація Git Manager на основі Gittyup повністю згенерована Codex.

## Можливості

- Перспективи Main і History з навігацією репозиторіями та гілками, станом файлів, графом комітів і панелями зі змінюваним розміром.
- Unified і side-by-side diff, фільтр файлів, stage/unstage (зокрема вибраних змін), Discard із підтвердженням та Index Editor.
- Діалог коміту з amend, Commit & Push і скасуванням останнього коміту.
- Основні операції Git: fetch, pull, push, merge, rebase, cherry-pick, stash і blame.
- Git Flow із конфігураціями Full і Light, власними префіксами гілок і remote, окремими діалогами Configure, Start, Integrate і Finish. Integrate пропонує merge або rebase; Finish — merge commit, squash або rebase. Fetch і видалення локальної/віддаленої гілки задаються явно. Після розв'язання конфліктів незавершену операцію можна продовжити або скасувати.
- Налаштовуваний toolbar, вбудований Conflict Solver та перевірки whitespace і довжини рядків.

Каталоги англійської та української мов доступні; наповнення українського перекладу відкладене, неперекладені рядки показуються англійською. Деталі — у [нотатках про локалізацію](docs/DEVELOPMENT.md).

## Встановлення на Ubuntu

Якщо у вас є пакет Git Manager `.deb`, відкрийте його у встановлювачі Ubuntu або виконайте:

```sh
sudo apt install ./git-manager_0.9.0_amd64.deb
```

Пакет містить зафіксований рушій git-flow-next 2.1.0 і ярлик застосунку. Цільове середовище — Ubuntu 26.04 amd64. Пакети CI завантажуються з **Artifacts** на сторінці відповідного [запуску GitHub Actions](https://github.com/just-better-code/git-manager/actions/workflows/build.yml). Самостійне збирання описане нижче; деталі перевірок — у [docs/HANDOFF.md](docs/HANDOFF.md).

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

Workflow [GitHub Actions](https://github.com/just-better-code/git-manager/actions/workflows/build.yml) налаштований на push, pull request і ручний запуск. Він збирає проєкт на Ubuntu 26.04, готує зафіксований рушій Flow, виконує вибрані перевірки, збирає та верифікує `.deb`. Поточний стан запуску дивіться на сторінці workflow.

## Коротко про Git Flow

1. Відкрийте **Branch → Git Flow** і виберіть **Full** або **Light**. Налаштуйте для репозиторію назви гілок, префікси й remote.
2. Натисніть **Start Feature**, щоб створити topic-гілку. Виберіть базову гілку, тег або коміт і вкажіть, чи виконувати Fetch.
3. Використайте **Integrate**, щоб додати батьківську гілку до topic, вибравши merge або rebase та потребу у Fetch.
4. У **Finish Feature** виберіть merge commit, squash або rebase, перевірте повідомлення та вкажіть, чи видаляти локальну або віддалену гілку. Віддалена гілка видаляється після успішного локального завершення.
5. Якщо операція зупинилася через конфлікти, розв'яжіть їх, додайте файли до index, знову відкрийте Git Flow і натисніть **Continue**. **Abort** скасовує незавершену операцію. Finish і Continue не виконують автоматичного Push.

Докладніше про відновлення після помилок і крайові випадки читайте в [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md), про реалізовані сценарії та прогалини — у [docs/SMARTGIT-PARITY.md](docs/SMARTGIT-PARITY.md), а про передачу й перевірки — у [docs/HANDOFF.md](docs/HANDOFF.md).

## Подяки

Git Manager створено на основі Gittyup, який продовжує GitAhead; авторство upstream і ліцензію MIT збережено. Набір іконок команд — [Lucide](https://lucide.dev/), що базується на [Feather](https://feathericons.com/). Повідомлення про ліцензії ISC і MIT збережені в [rsrc/lucide/LICENSE](rsrc/lucide/LICENSE) та пакеті Ubuntu. Іконки команд проєкту мають ліцензію MIT; див. [rsrc/commands](rsrc/commands/README.md).
