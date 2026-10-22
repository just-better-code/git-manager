# Розробка Git Manager

## Команди

`scripts/dev.sh` виконує configure/build/test/run. Типово використовується `build/release`; `BUILD_JOBS` задає паралельність, типово 2. Перед тестами збирається `check_build`: звичайний target `all` не гарантує наявність усіх тестових executable.

Тестуйте зміни Git-стану на тимчасових репозиторіях. Не використовуйте основний проєкт чи сторонні робочі репозиторії як фікстури.

## Компоненти

- `src/ui/MainWindow.*` — перемикання репозиторіїв через ліву колонку й навігація гілок.
- `src/ui/RepoView.*` — перспективи, зв'язок панелей із репозиторієм, refresh.
- `src/ui/DetailView.*`, `DoubleTreeWidget.*` — commit, файли, staging, Unified і blame.
- `src/ui/SideBySideDiff.*` — вирівняне текстове порівняння, прокрутка, навігація.
- `src/ui/DiffEditor.*` — read-only Qt editor з окремими номерами рядків і fold controls. Стилі синтаксису отримує з наявного TextEditor/Scintilla/Lexilla; лексер бачить повний текст сторони, включно зі згорнутими ділянками. UTF-8 offsets лексера переводяться у UTF-16 ranges QTextLayout, включно з surrogate pairs. Для тексту понад 2 Mi символів синтаксис вимикається, порівняння лишається доступним.
- `src/ui/IndexEditorDialog.*` — три native TextEditor, незалежні чернетки Index/Working, block/line transfer, undo та асинхронне збереження. `src/git/IndexEditorState.*` — snapshot HEAD/index/worktree і атомарні транзакції без UI/native repository handles у worker.
- `git::Patch::forDisplay` відновлює повний postimage native diff у пам'яті та будує окрему read-only patch із context/whitespace options. Для staging використовується оригінальний diff; filtered patch не застосовується до індексу.

Для side-by-side `DoubleTreeWidget` запитує повний display patch (`context=-1`); видимість контексту визначає `SideBySideDiff`. У його логічній моделі рядки спарені, але кожна текстова сторона має власні visible/boundary mappings. Відсутні на стороні рядки не стають порожнім текстовим padding: користувач явно прибрав великі порожні прямокутники. Реальні порожні рядки файлів зберігаються. Номери й контроли згортання відокремлені від source text, рядків `@@` немає. Центр малює криву між реальними old/new spans. Прокрутка синхронізується через відповідність рядків і межу вставки/видалення; пряме копіювання scrollbar value знову змістить сторони. Під час render та програмної навігації блокуйте взаємний scroll feedback. Згортання й пошук не створюють застосовуваних staging patches. Native Unified і надалі виконує частковий staging та розв'язання конфліктів.

Навігація файлів повинна завантажувати лише активний renderer. Приховані Blame та Unified раніше також читали/лексували кожний вибраний файл, а Unified отримував до трьох копій файла через колонки selection. `selectedIndices()` повертає лише column 0; `DiffView::canFetchMore/fetchMore` враховують `enable(false)`. Для side-by-side робоче порівняння використовує literal pathspec вибраного файла, включно з назвами з `[]`, замість повторного diff усього репозиторію.

`Workspace::fileNavigationAvoidsHiddenEditors` перевіряє цей шлях на тимчасовій фікстурі. На пряме доручення користувача його можна запустити з `GIT_MANAGER_PROFILE_REPOSITORY=/path/to/repository` для read-only профілювання навігації реального репозиторію. Тест не виконує stage/commit/checkout; окремо звіряйте HEAD, індекс і worktree до/після. Операції, що змінюють Git-стан, і надалі перевіряються лише на тимчасових фікстурах.
- `src/git/GitFlow.*` — асинхронний запуск engine, конфігурація, блокування одночасних Flow-операцій між вікнами.
- `src/ui/GitFlowDialog.*` — конфігурація Full/Light й операції.

## Граф вибору Merge/Rebase

`CommitGraphPicker` використовує read-only factories моделі/делегата CommitList, без status row, stars, mutation menu та selection-driven diff. Roots, tracked upstream refs і text filter належать лише picker, не змінюють налаштування основного журналу. Walker читає bounded pages асинхронно, зі скасуванням/generation guard. Явний історичний target шукається наступними pages зі збереженням контексту. Text filter показує matching nodes без вигаданих edges між пропущеними комітами. Repository wrappers створюються на GUI-потоці: їхній спільний registry не підтримує одночасну зміну з різних потоків. Робочий read-only handle окремий, destruction чекає bounded worker. Початкове створення native badges ще синхронне, як в основному журналі; затримку на дуже великих refs поки не вимірювали.

MergeDialog має явні flags: Create Merge-Commit = Merge|NoFastForward, Working Tree = Merge|NoFastForward|NoCommit, Squash = Squash, Rebase = Rebase. Це не залежить від legacy CommitMergeImmediately. More залишає allow-fast-forward/ff-only. У всіх accepted handlers слід передавати target.annotatedCommit(), якщо reference порожній, інакше вибраний проміжний коміт загубиться. HEAD/branch перевіряються повторно на accept; Cancel не записує Git. `MergeTarget` перевіряє реальні state/content/parents для всіх режимів, ff-кандидатів і arbitrary non-tip target; `CommitGraphPicker` — reachability roots/track/filter, deep target та відсутність side effects.

## Мережеві дії

RemoteActions створює меню Pull/Sync/Apply із захопленим QPointer власника на показі меню; stash action містить OID, який native runner повторно визначає перед записом. Dropdown призначається QToolButton, а не shared QAction: інакше пункт Pull основного меню перетвориться на submenu замість виконання дії. Shared command IDs — pull/sync/applyStash/popStash/fetchMore; toolbar config v3 мігрує лише точний попередній default, без примусового повернення команд у власні layouts.

Sync фіксує branch/upstream/destination і незмінні remoteName/remoteUrl. Native remoteReady може переписати URL instance з локального шляху на file://; порівняння з цим мутованим об’єктом давало хибну відмову. Pull повторно перевіряє HEAD після fetch. Completion існує для up-to-date, fast-forward, merge commit та rebase; conflict/abort скидають його. Підмодулі передають aggregate success і завершуються до наступного Push. NoAutoPush у Sync пригнічує лише автоматичний push його merge-коміту, зберігаючи налаштовану merge/rebase policy. Відхилення refs сервером вважається failure навіть при загальному result 0.

Fetch More передає реальний depth у libgit2 1.9+, INT_MAX означає unshallow; старі бібліотеки повідомляють unsupported. Тест використовує тимчасовий git daemon 127.0.0.1 й доводить 2→5 commits→повну історію. Sandbox забороняє listen, тому цей один тест потребує локального network escalation. У всіх explicit-network fixtures вимкнути startup autofetch: Test::refresh чекає status, але не network watcher; інакше spy побачить чужу початкову передачу та хибно підтвердить depth.

## Git Flow context та recovery

`GitFlowContext::read` визначає primary action toolbar за конфігурацією engine й журналом, literal topic prefixes та ancestry configured parent. Основна гілка пропонує Start; topic з parent-only commits — Integrate; актуальний feature/release/hotfix — Finish. Support не має Finish, pending recovery має пріоритет навіть при detached HEAD. Контекст читається асинхронно з debounce/generation guards; конкретну дію toolbar лише відкриває в GitFlowDialog для перегляду та підтвердження. Publish/Track потребують доступного configured remote. Dropdown лишає Configure й інші підтримувані операції. `FlowToolbar` перевіряє реальні Full/Light round trips, custom prefixes, інші topics, recovery та UI routing.

Engine зафіксований на git-flow-next 2.1.0. `GitFlow::recovery()` читає його `gitflow/state/merge.json` через `git rev-parse --git-path`; шлях належить поточному worktree, а lock — common git dir. Не визначайте операцію за HEAD: update/rebase може лишати detached HEAD, а finish переходить на базову гілку. У журналі `branchName` відрізняється для finish/update; використовуйте `fullBranchName` і фактичний prefix, включно з префіксами без `/`.

Engine journal не містить усіх прапорців Finish. Перед початковим finish/update Git Manager атомарно записує власні параметри в `git-manager/flow-recovery.json` усередині git dir. Вони використовуються лише при збігу action/topic/full branch. Continue повторює початкові keep/squash/rebase/message та завжди задає `--no-push --no-pushtag --keepremote --no-fetch`. Ці явні прапорці мають вищий пріоритет за [конфігурацію engine 2.1.0](https://github.com/gittower/git-flow-next/blob/v2.1.0/CONFIGURATION.md). Якщо власного metadata немає, Continue лишає локальну гілку. Після завершення або abort metadata прибирається; файл engine не редагується.

Незавершена операція блокує нові Flow-команди й reconfigure. Некоректний журнал показується як помилка; не вгадуйте recovery action. UI приховує звичайні controls і показує правильну гілку, напрям інтеграції та Continue/Abort. Support не має Finish у референсі: generic engine finish може інтегрувати її в main, тому цей шлях не пропонується в Git Manager. Для старту support потрібен вибір тега/коміту; startpoint передається окремим аргументом без shell.

GitFlow tests перевіряють refs/content, Full/Light × merge/rebase × continue/abort, release з повідомленням тега та незмінним bare remote при ввімкнених push/pushtag у конфігурації, а також recovery у linked worktree. Workspace перевіряє reopen діалогу при detached HEAD, реальне продовження rebase, support від вибраного тега й вибір поточної гілки замість першої в списку.

Панель гілок фізично розташована в MainWindow, але належить певному RepoView. Властивість `repositoryView` визначає власника через `RepoView::parentView()`. Не замінюйте її посиланням на випадково активне вікно: checkout може потрапити в інший репозиторій. Зовнішні QWidget-посилання зберігайте як QPointer, якщо Qt може знищити їх раніше власника логіки.

`QSplitter::addWidget/insertWidget` змінює parent віджета. При перестановці панелей перевіряйте lifetime, ancestor lookup, фокус, сигнали й деструктори.

`git_patch_from_buffers` зберігає вказівники на вхідні дані. `git::Patch` утримує QByteArray для обох сторін протягом життя native patch; локальні тимчасові buffers без такого ownership спричиняють пошкоджений diff після повернення з функції. Перевіряйте actual content після повернення, включно з кількома вставленими рядками та відсутнім newline.

У connect із lambda, що захоплює QWidget, задавайте цей віджет як QObject context. RepositoryNotifier переживає закриту вкладку, коли git::Repository ще зберігається в іншому місці; contextless callback тоді звертається до вже знищеного UI. Перевірка toolbar у Workspace закриває й повторно відкриває той самий repository handle та виконує staging для виявлення таких помилок.

## Перспективи й фокус

Постійний ReferenceView має hierarchical model з єдиним невидимим root: Local Branches, кожний remote, Tags, Stashes. Не встановлюйте rootIndex у parent вибраного leaf: це знову приховає інші секції. Popup ReferenceList зберігає плоску модель і tabs. Recursive proxy filter використовує повний шлях для всіх типів refs; групи без збігів прибираються. При пошуку розкривайте збіги після proxy layout events; після очищення відновлюйте лише вручну згорнуті шляхи. Checkout у persistent ReferenceWidget не повинен закривати дерево, як успадкований dropdown.

У History не позиціонуйте автора/комітера/дату через `move()` та ручні size hints: довга локалізована дата обрізалася у вузькій панелі. Використовується Qt layout із word wrap, а metadata stack має вертикальну політику Maximum. Workspace перевіряє фактичні межі labels, ширину панелі та перемикання Main/History з довгими даними й українською датою.

`RepoView::panelWidget/focusPanel` адресують branches, files, changes, journal, commit та output; Repositories належить MainWindow. Фокус Commit переводить історичний вибір у working tree і відкриває composer. При переході до згорнутої панелі `MainWindow::revealPanel` відновлює доступне місце в ancestor splitters.

Геометрія зберігається за `workspace/<0|1>/`: `splitter` — вертикальний RepoView, `detailSplitter` — граф/деталі в History, `outerSplitter` — ширина лівої колонки, `navigationSplitter` — репозиторії/гілки. Перед перестановкою панелей зберігається стара перспектива; Reset очищає геометрію лише поточної. Не записуйте розміри неактивних вкладок поверх активної перспективи при закритті вікна.

`navigationVisible` зберігає явне приховування колонки для поточної перспективи. За відсутності цього ключа старий zero-width `outerSplitter` відновлюється: upstream AutoHideRepoSiderbar після double-click ховав спільну колонку репозиторіїв і гілок. Цю поведінку та опцію прибрано; старе значення ігнорується. Workspace відтворює double-click із legacy setting=true, перевіряє Main/History, міграцію згорнутого стану, явний toggle, focus recovery, Maximize і reopen.

Maximize у MainWindow проходить реальну Qt-ієрархію від активної панелі до central widget, запам'ятовує видимих сусідів і splitter states. Відновлення показує лише раніше видимі widgets і повертає splitter states від зовнішніх до внутрішніх. Тимчасово приховані widgets зберігаються як QPointer. Виходьте з Maximize перед перемиканням перспективи, вкладки або закриттям; не записуйте тимчасову геометрію у settings.

Workspace перевіряє focus усіх команд у двох перспективах; шість вбудованих панелей також перевіряються на розгортання й відновлення. Commit відкриває окремий діалог. Верхній tab bar прихований; зміна репозиторію не додає смугу вкладок. Для зміни доступної площі перевіряйте пропорції, а не рівність пікселів. Перед screenshot дайте Qt завершити layout events. Output має перерозподіляти всі поточні секції RepoView; старе `setSizes({1, height})` працює лише з двома секціями й ламає новий workspace.

Під час `QTRY_*` не утримуйте raw pointer до кнопки конкретного hunk: DiffView асинхронно замінює FileWidget/HunkWidget. Повторно знаходьте кнопку через стабільний DiffView у кожній перевірці. Інакше сам тест може впасти після refresh, хоча потрібна кнопка вже існує в новому widget. На offscreen після закриття modal dialog явно активуйте батьківське вікно у фікстурі перед перевіркою фокусу.

## Ubuntu-пакет

`bash scripts/dev.sh package` після успішної збірки створює `.deb` у `build/packages/`. Потрібні `dpkg-deb`, `dpkg-shlibdeps` (пакет dpkg-dev) і підготовлений git-flow-next із ліцензією. Скрипт встановлює CMake component у тимчасовий DESTDIR, додає engine в `/usr/libexec/git-manager/`, desktop launcher та документацію. Системні файли розробника не змінюються.

ABI-залежності визначаються з фактичних executable. Поточний preview зібраний на Ubuntu 26.04 amd64; для старішого Ubuntu потрібно збирати на відповідній системі. Перевіряйте metadata, `desktop-file-validate`, запуск розпакованого пакета, відсутність build paths у RPATH та `apt-get --simulate install` перед передачею користувачу.

Повторювані перевірки зібрані в `bash scripts/dev.sh verify-package build/packages/<package>.deb`. Скрипт розпаковує пакет у власний тимчасовий каталог у build, перевіряє архітектуру, executable, ярлик, іконку, ліцензії, host libraries і RPATH, версії app/Flow та чотирисекундний offscreen-запуск. XDG config/data/cache ізольовані, DBus підключення до користувацького застосунку вимкнене. Завершує перевірку симуляцією apt і SHA-256; нічого не встановлює. Потрібні runtime-залежності пакета на поточному Ubuntu та `desktop-file-validate`/`readelf`.

## Локальні залежності без sudo

У поточному середовищі є Qt 6.10.2, але спочатку бракувало Core5Compat, OpenSSL і libssh2 headers. Системна установка вимагала інтерактивного sudo; для перевірок .deb-пакети розпаковані в ігнорований `build/deps/sysroot`.

- Передавайте `PKG_CONFIG_PATH` для локальних `.pc`, `CMAKE_PREFIX_PATH` і `Qt6Core5Compat_DIR` для локального Qt-модуля. Системний Qt6Config не завжди знаходить модуль з іншого префікса.
- OpenSSL має multiarch headers у `usr/include/x86_64-linux-gnu/openssl`. Зберігайте include paths або створюйте абсолютні symlink лише в локальному sysroot.
- Якщо CMake знайшов `.a` через відсутню runtime `.so` у sysroot, використовуйте встановлені shared libraries відповідної версії; інакше можуть бракувати транзитивних залежностей OpenSSL.
- CMake-targets `git` і `ui` мають включати `${LIBSSH2_INCLUDE_DIRS}` для нестандартного префікса.

Це особливості локального sysroot, а не звичайного встановлення dev-пакетів у системі.

## Візуальна перевірка

Оновлюйте inventory `.reference/` перед змінами: користувач доповнює його протягом задачі. Каталог локальний та ігнорується Git. Discover виключений.

```sh
GIT_MANAGER_SCREENSHOT_DIR="$PWD/build/verification" \
  ctest --test-dir build/release --output-on-failure -R '^Workspace$'
```

Переглядайте обидві перспективи й Git Flow-діалог. Перевіряйте частково staged файл, historical commit і перемикання двох репозиторіїв. Знімок порожнього репозиторію не доводить правильність даних у панелях.

## Походження й оновлення

База — Gittyup `0115d943a8692fee20642060659ddc668904bcd9`, MIT. Власний remote — `git@github.com:just-better-code/git-manager.git`. Upstream remote прибраний за вказівкою користувача.

Автоматичне оновлення з релізів Gittyup типово вимкнене, щоб персональна збірка не замінилася upstream-бінарником. Ресурси й переклади зберігають upstream-назви для сумісності.

## Монохромні іконки

Основні команди, welcome actions і службові cloud/error icons використовують Lucide. Незмінені SVG та повна ISC/Feather MIT ліцензія лежать у `rsrc/lucide/`; точна ревізія зафіксована в README цього каталогу. `Icons::get` малює SVG через Qt Svg з `WindowText`, `Disabled/WindowText` або `HighlightedText` поточної палітри. Не додавайте desktop theme fallback до цих команд: він повертає суміш стилів і кольорів. Логотипи Git-провайдерів і кольори статусів наразі збережені.

Використовуйте `Icons::get` для нових command icons; завантажуйте SVG з тієї самої ревізії, додавайте в `resources.qrc`. Розміри задавайте в логічних пікселях; Qt < 6.8 передає в `scaledPixmap` фізичний розмір, тому engine має сумісну гілку. Workspace перевіряє зміну палітри для того самого QIcon, normal/active/disabled/selected і масштаби 1/1.5/2. До пакета входить `lucide-LICENSE`, перевірювач вимагає його наявності.

CMake target застосунку досі називається `gittyup`, а `git-manager` — це його output filename. Для звичайного збирання використовуйте default target; Make може прийняти `--target git-manager` за вже готовий файл і не виконати relink. Пакувальник тепер виконує default build перед staging, щоб `.deb` завжди містив актуальний застосунок і helpers.

## Діалог коміту, інвентар файлів і мови

CommitEditor живе у persistent `WorkspaceCommitDialog`, тому чернетка переживає Cancel. Це справжні операції індексу базового клієнта: checkboxes / Stage All / Unstage All змінюють staging; Cancel їх не відкочує. `RepoView::commitCreated` закриває діалог і очищає чернетку після успіху, включно з відкладеним підтвердженням detached HEAD. `MenuBar::instance` шукає MainWindow через ancestors, оскільки `widget->window()` тепер може бути QDialog. Перед знищенням RepoView ставиться `closing`; MainWindow::currentView не повертає його для focusChanged callbacks під час знищення children. Commit focus відкриває діалог; maximize перевіряється лише для вбудованих панелей.

`WorkingTreeFiles` читає tracked/index flags та ignored через NUL-separated git ls-files. Список додаткових файлів — presentation layer; не домішуйте unchanged/ignored до native status diff. Supplemental leaf має patch index -2, не є папкою, не має staging checkbox і не потрапляє у patchIndices / diff lazy-loading. Native staging зберігає індексні біти під час unstage та пропускає flagged paths під час stage. Зміна бітів через git update-index передає NUL paths у stdin, перевіряє tracked stage-0 entries та зберігає staged blobs. Асинхронний inventory captures лише workdir; generation відкидає результати після зміни selection, loading або закриття UI.

Toolbar `spacer` — QWidgetAction з Expanding size policy, який зберігається серед command IDs. При явному spacer автоматичний кінцевий spacer не додається. Повторні spacers допускаються для груп; separator має фіксовану ширину.

`perspective` — одна toolbar action з назвою/іконкою протилежного компонування; прямі `command.main/history` лишаються в меню. MainWindow оновлює її при workspaceLayoutChanged, а звичайний updateInterface — при перемиканні репозиторіїв. Старі toolbar IDs `main/history` нормалізуються в один `perspective`. `search` — persistent QWidgetAction у звичайному реєстрі команд, який не можна видаляти разом із generated spacer actions. Міграція toolbar/configVersion=2 один раз переносить колишнє примусове поле пошуку в список; після цього його явне прибирання зберігається. При приховуванні поля скидається фільтр, а не лишається невидимий активний пошук.

Мови задаються розширюваним CMake-списком. Він генерує UI registry та package manifest supported-languages.txt; package verifier порівнює його з фактичними QM-каталогами. Resolver вибирає доступний exact/base locale та fallback en, не завантажуючи сторонні старі переклади навіть за попереднім налаштуванням ru. Qt translation path визначається через qmake -query. Під час доповнення TS залишайте неперекладене unfinished; зберігайте placeholders та HTML. Після lupdate перевіряйте й актуалізуйте український каталог.

Точковий відкат side-by-side: UI зберігає незмінені raw worktree bytes та повний unfiltered buffer patch; підтвердження захоплює саме цей snapshot із QObject context. `Patch::revertWorkdirBlock` повторно читає index і literal-path diff, перевіряє обидва buffers, відновлює один contiguous +/- block з повного fresh patch і атомарно записує QSaveFile. Git worktree filters застосовуються з перевіркою точного roundtrip вихідних bytes; помилка фільтра не може нормалізувати чужі незмінені дані. Немає запису index. Не використовувати Ignore WS display patch для мутацій. Контроли створюються лише для видимих блоків та перевикористовуються при прокрутці; у history/staged та під час loading вони приховані.

Index Editor зберігає canonical bytes індексу; Working → Index проходить Git clean filters, а Save Working зберігає raw bytes. BOM/CRLF/EOF не нормалізуються через Qt plain text: використовуйте native Scintilla `get_text_range(0, textLength())` і перевіряйте lossless encoding roundtrip. Для Save Index утримується справжній index.lock, перевіряються HEAD та selected entry; оновлюється свіжий альтернативний index у тій самій директорії (важливо для split index), потім QSaveFile атомарно замінює справжній index. Чужі staged entries, mode та assume/skip bits зберігаються. Save Working незалежний і перевіряє зовнішні зміни файла. Діалог блокує повторний запис, не втрачає чернетку при помилці й чекає завершення value-only worker перед destruction.

Worktree watcher навмисно не обходить `.git`; окремий QFileSystemWatcher стежить за HEAD/index/refs/packed-refs/config і common dir linked worktree. Після atomic rename watch відновлюється; fingerprint відсікає objects/logs/cache і повторну реакцію на власний refresh. Для чистого worktree рядок Working Tree лишається доступним за Show Clean Status: clean не повинен автоматично переводити користувача на файли щойно створеного коміту. `statusChanged(bool)` визначає фактичну dirty diff, а не саму присутність цього рядка.

Persistent stash leaves мають власну OID identity, а не тільки `refs/stash` чи поточний `stash@{n}`. Apply/Pop/Drop повторно знаходять індекс за OID безпосередньо перед операцією; Drop робить це після підтвердження. Не зберігайте row із відкритого меню як ціль мутації. Відновлення selection треба підключати лише до активної моделі CommitList і після її QItemSelectionModel: інакше Qt скидає щойно відновлений старіший stash, а прихований walker перезаписує вибір видимого списку.

`QPlainTextEdit::blockBoundingGeometry` може обмежувати координату далекого offscreen блока навіть за сталої висоти рядків. Для кінця кольорового span, рамки або видимості hunk button запитуйте `rowY(first + count)` окремо; `rowY(first) + count * rowHeight()` створювало хибне накладання через незмінені рядки. Колір центральних spans має відповідати тексту: paired replacement — amber, надлишкова вставка/видалення — green/red. Логічний блок навігації/відкату при цьому лишається одним.

Частковий Stage/Unstage у side-by-side використовує `IndexEditorState::blockPatch/applyBlock` із canonical snapshot, а не display patch. Stage перевіряє raw working bytes/existence і повторний результат clean filters; Unstage не записує Working і дозволяє його новіші зміни. Контроли вмикаються лише після асинхронної перевірки відповідності повного патча; Ignore WS, History та HEAD→Working не дають записувати блоки. EOF annotations не розділяють один contiguous +/- block. Binary attributes перевіряються також backend, незалежно від renderer. Спільна index transaction зберігає staging інших файлів; зняття останнього блока доданого файла видаляє entry замість створення порожнього staged файла.

Половини side-by-side мають однаковий stretch у QHBoxLayout, центральний QWidget фіксованої ширини 44 px замінює splitter handle. Користувач явно прибрав resize цієї межі: ArrowCursor на смузі, PointingHandCursor лише на кнопках. Stage змінює лівий Index, Unstage — правий Index, Discard — правий Working; кнопка стоїть на target side і target span/boundary. Glyph визначається source: ←/→ для перенесення рядків, × для видалення без source lines. Logical block IDs і guarded Git operations від glyph не залежать.

`UndoLastCommit` виконує mixed reset останнього локального коміту зі збереженням exact working/untracked bytes. Після асинхронного inspect є підтвердження з Cancel за замовчуванням; apply перевіряє snapshot HEAD/branch/index, pending operations і відомі remote refs. Транзакція утримує справжній index.lock, готує alternate index нового HEAD та `git update-ref --stdin` із prepare/commit і expected old OID. Не створюйте HEAD.lock вручну: Git сам бере його при prepare поточної гілки. Після prepare повторно перевіряється symbolic HEAD. Індекс замінюється перед commit refs; при невдалому commit відновлюється, лише якщо branch лишилася на старому OID. Ambiguous commit лишає backup та явну помилку замість перезапису нового стану.

Undo очищує staging; staged-only bytes можуть відрізнятися від working bytes, тому не можна обіцяти, що вони буквально стануть unstaged без зміни Working. Коли staging був, оригінальний index зберігається у `undo-index-backup-*` усередині Git directory, розгорнутий із split index у standalone index. Шлях доступний у Details після успіху; це стандартний Git index, придатний для read-only читання через `GIT_INDEX_FILE` та `git show :<path>`. Автоматичного UI відновлення backup поки немає. Перший commit повертає unborn branch; merge — first parent; detached HEAD і відомий published commit відхиляються без мережевої операції.

У shallow repository `rev-list --parents` приховує недоступних батьків boundary-коміту. Undo читає raw parent headers через `cat-file -p` та перевіряє доступність першого батька до підтвердження; shallow boundary не можна трактувати як перший коміт. Для clean filters libgit2 preload index відхиляє split-index extension `link`: лише в цьому випадку `cleanWorking` розгортає приватну копію index поруч із справжнім, задає її isolated repository handle і повторює filter lookup. Реальний index залишається byte-identical після load. У test fixtures `update-index --chmod` може також stage working content — змінюйте mode до запису навмисних unstaged змін.

Lua-конфіги копіюються в build/Resources на етапі configure. Зміна `conf/*.lua` сама по собі не оновлює стару копію біля binary: перед UI QA треба configure або явний copy_if_different зміненого ресурсу в application/test Resources. Ubuntu install rules беруть конфіги безпосередньо з `conf/`; вміст готового пакета перевіряти окремо. Для shortcut default `gm` не плутати старий ресурс `ga` із збереженим власним ім’ям користувача.

## Групи репозиторіїв, вибірковий stash і навігація Index Editor

RepositoryGroups зберігає UUID/name/paths у власному QSettings array, незалежному від Recent. Видалення групи/члена не пише у репозиторій. SideBar використовує локальну QStandardItemModel та recursive QSortFilterProxyModel; ідентичність дій — normalized path, а не proxy row. Drag додає membership із CopyAction. Drop безпосередньо на group item має row/column = -1/-1. Перебудова моделі coalesced через QTimer: після currentChanged треба заново вибрати активний tab уже в новій моделі, інакше новий tab може лишити старе виділення. Фільтр тимчасово розкриває збіги без перезапису collapsed state. Missing bookmark, який згодом стає symlink, порівнюється за поточною нормалізованою ціллю при add/remove.

SelectiveStash працює з value-only snapshots та native Git literal/NUL pathspec. Приватний index починається з HEAD і містить лише selected staging; stash tree/index-parent тому не захоплюють чужих staged entries. Реальний index.lock утримується під час save; cleanup working обмежує native Git pathspec, а свіжий index змінює лише selected entries. Snapshot включає HEAD/branch, raw index і selected working bytes/permissions. Незавершені операції, selected symlink/submodule/assume/skip відхиляються з поясненням. Якщо Git уже зберіг stash, а наступний крок не вдався, UI показує recovery OID; atomic rollback робочих файлів не обіцяється. Старий refs/stash не можна вважати новим успішним stash без зміни reflog.

Rename знаходить свіжий stash за OID під ref transaction lock, створює commit з тим самим tree/parents/author/committer і новим message та перебудовує reflog, зберігаючи інші записи, порядок і timestamps. Дубльований OID у кількох entries відхиляється. Async log callbacks тримають QPointer; legacy All/Apply/Pop/Drop не запускаються паралельно з selective/rename worker. Native `stash apply --index` може відмовити поверх unrelated dirty partial staging, навіть якщо stash trees для цих шляхів дорівнюють HEAD. Roundtrip перевіряється в clean sibling worktree, а оригінальні чужі bytes/flags/staging окремо лишаються незмінними.

IndexEditorDialog має власну correspondence через current Index draft для HEAD/Working, окремі source/document-visible mappings із wrap/hidden lines і feedback guard. Прокрутка не пересуває caret/selection; повторне Link scrolling одразу синхронізує з останнім anchor. Блоки/overview перебудовуються debounced після редагування/Undo, тому screenshot чекає актуальних controls, а не тільки тексту. Навігація не змінює raw source bytes, Undo або Save baselines. Three-way поведінка реалізована за цим контрактом; наявні screenshots не доводять точного алгоритму SmartGit.

Розширені Flow finish options походять із локальних help/docs pinned git-flow-next 2.1.0, а не з окремого screenshot. Configured choice не додає CLI override; явні negative choices зберігаються й відновлюються як negative flags. Journal recovery повторює strategy/FF/tag/sign/messages та keep-worktree/no-verify разом із постійними локальними no-push/no-pushtag/keepremote/no-fetch. QMessageBox у UI-тестах підтверджується натисканням справжньої Yes-кнопки: done(Yes) не встановлює clickedButton для static question і може повернути Cancel.

ExternalToolsDialog редагує Diff і Merge незалежно в одному діалозі: лише found presets, radio, inline args та Use custom. Збереження використовує штатні *.tool і *tool.<name>.cmd; existing template token/shell flags не переписуються при open. Конфлікт preset name із власним executable отримує окремий git-manager-preset-* ID, щоб не стерти custom. Імена з крапками парсяться як exact prefix/suffix, не section(1). Empty *.tool явно обирає built-in. Після закриття Configure обидві Settings combos перечитуються під QSignalBlocker; data містить стабільний tool ID, а не локалізований текст. Fake executable перевіряє фактичний argv з quoted placeholders, пробілами та спеціальними символами без запуску справжньої зовнішньої GUI.

BranchNameInput застосовує Settings::normalizeBranchName до видимого input, зіставляючи cursor за нормалізованим prefix. Параметр вимкнений початково; default replacement `-`, замінюються тільки ASCII spaces. New/Rename використовують existing git::Branch::isNameValid після зміни input; Flow застосовує це тільки до Start. Finish/track/current refs і конфігуровані prefixes не нормалізувати. Кінцеву ref validation не замінювати однією перевіркою replacement; значення може бути порожнім або містити кілька символів.

## Local workflows, clone depth та огляд diff

ResetWorkflow готує value-only snapshot HEAD/ref/index/target у worker. Soft змінює HEAD, Mixed також index, Hard також tracked working files. Hard має окреме підтвердження й перевірку untracked/ignored collisions; unrelated bytes зберігаються. Перед записом перевіряються locks, незавершені операції, stale state й інша worktree з тією самою гілкою. Native git_reset не є однією атомарною транзакцією для всіх файлів: після невдалого attempted write оновлювати UI і чесно показувати можливий частковий стан. Linked worktree використовує власний index.

WorkingFileOperations Move переносить raw working bytes, а tracked index entry — окремо, з тим самим staged OID/mode. Реальний index.lock і приватний свіжий index зберігають стороннє staging, flags та split index. Target і його ancestors перевіряються проти filesystem/index/HEAD; overwrite заборонений. При відмові commit index виконується rollback working rename або вказується recovery path. Untracked Move не додає файл до index. Selected symlink/submodule/assume/skip/intent-to-add/staged deletion явно відхиляються.

Fix Line-Endings явно перетворює raw LF/CRLF, зберігає BOM, byte order та EOF; підтримує UTF-16/32 лише з BOM. Binary/NUL і Git binary attributes відхиляються. Clean/smudge filters не виконуються, staged bytes не змінюються. Snapshot batch повторно перевіряється перед записом, файли готуються через QSaveFile; після часткового failure UI вказує changedPaths/failedPath. Не обіцяти атомарного запису всього batch.

Clone depth — opt-in «Limit history to»; native libgit2 ≥1.9 отримує fetch_opts.depth та GIT_CLONE_NO_LOCAL для справжнього shallow clone локальних URL. Старі engines відхиляють depth, а не мовчки клонують повну історію. Повний clone лишається default. ClonePage complete тільки після native success; failed clone не переходить у Repository::init. Destructor скасовує/очікує worker до знищення його controls.

SideBySideDiff має дві 6px overview-смуги зовні дзеркальних scrollbar/number gutters. Маркери походять із logical source spans, viewport outline — із власних source mappings кожної сторони. Перехід по маркеру користується наявним jumpToChange, не синхронізує дві різні source sides через однаковий scrollbar ratio і не додає synthetic rows. Перевірені вставка/видалення 80 рядків, folds і віддалений marker із точними copied source bytes.

## Undo draft, tracking та ознака локальних комітів

UndoLastCommit snapshot містить повне `%B` original HEAD з UTF-8. Тільки successful changed result передає його CommitEditor::offerUndoneMessage. Порожній draft заповнюється; непорожній лишається й отримує явну Use undone message. Заміна — один QTextCursor edit block, Ctrl+Z відновлює попередню чернетку; Cancel/error не пропонують нових message, successful commit очищує suggestion. Якщо до Undo був Amend, editor повертається до звичайної чернетки.

ReferenceModel читає `git for-each-ref` upstream fields у value-only worker без optional locks/lazy fetch. `=`, `>N`, `<N`, `>N <M`, `? … (missing)` відрізняють equal/ahead/behind/diverged і відсутній cached upstream. Completion має generation/cancel guards і dataChanged без model reset; display label не змінює ref identity/EditRole/фільтр. `origin` скорочується тільки для same-named branch; інше ім’я лишається `origin/other`. Це локальний кеш, а не live server state. Первинні джерела символів: [SmartGit Branches View](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Branches-view), форматів — [Git for-each-ref](https://git-scm.com/docs/git-for-each-ref).

LocalOnlyRole у CommitList і graph picker означає reachable від refs/heads, виключаючи reachable від усіх refs/remotes. Native libgit2 worker має ізольований handle й cache за exact names/OIDs цих refs. Stash, tag-only і detached-only commits не стають помаранчевими лише через відсутність remote. Orange filled nodes/edges — local-only, решта нейтральні сірі; tooltip вказує cached semantics. Ідея orange outgoing підтверджена [SmartGit Journal View](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Journal-View); охоплення всіх local/remote refs і нейтральний tag-only стан — наш явний контракт. Класифікація обмежена 50 000 commits/250 ms після native next; при перевищенні результат повністю unknown/neutral, частковий набір не видається за істину. Unknown теж кешується до зміни refs. Worker cancel перевіряється між native calls; paint/filter не обходить історію. Native next сам по собі не переривається таймером.
