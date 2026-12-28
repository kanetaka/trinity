---
name: commit-message
description: 変更内容からtrinityの規約に沿ったコミットメッセージを作成する。コミットメッセージの作成・提案を依頼されたとき、およびgit commitを実行する前に使用する。
---

# コミットメッセージ作成スキル

リポジトリの履歴と規約に沿った、簡潔で意図の伝わるコミットメッセージを作成する。

## 手順
1. `git status` と変更差分を確認する
   - ステージ済みの変更がある場合は `git diff --cached` を対象にする
   - ステージ済みの変更がない場合は `git diff` と未追跡ファイルを確認し、コミット対象を把握する
2. 仕様が変わる変更が含まれている場合は、`doc/spec` と `doc/history` が更新されているかも確認し、漏れがあればユーザーに伝える
3. 下の規約に従ってコミットメッセージを作成する
4. 実際に `git commit` を実行する前には、必ず `privacy-check` スキルで変更内容とコミットメッセージに絶対パス・個人情報・機密情報が含まれていないか確認する

## メッセージ規約

### 言語
- 英語で書く

### 1行目（件名）
- 先頭大文字の命令形（Imperative mood）の動詞で始める（例: `Add`, `Fix`, `Refactor`, `Implement`, `Update`, `Rename`, `Move`, `Remove`, `Change`, `Switch`）
- `feat:` や `fix:` などのConventional Commitsプレフィックスは付けない
- 末尾にピリオド（`.`）を付けない
- 1行で変更の要点を簡潔に表す（目安72文字以内）

### 本文（必要な場合のみ）
- 単純な変更では省略する
- 変更点が複数ある場合や、設計判断・原因などの背景を補足すべき場合は、件名の後に1行空けてハイフン（`- `）の箇条書きで書く
- 各項目も先頭大文字の命令形で書き、末尾にピリオドを付けない
- 長い行は約72文字で折り返し、継続行はスペース2つでインデントする
- コードを見れば分かる細部ではなく、「何を変えたか」「なぜ変えたか」を書く

## 禁止事項
- 絶対パス、ユーザー名、メールアドレス、APIキー等の個人情報・機密情報を含めない
- 実際の変更内容に含まれない作業や推測を書かない

## 例

### 単純な変更
```text
Rename docs to doc
```

### 複数の変更や背景がある場合
```text
Add Azure Kinect point cloud streaming and fix upside-down rendering

- Stream colored point clouds from an Azure Kinect on a worker thread and
  add the Device menu, a status window and the --kinect option
- Keep the Sensor SDK optional so that the engine builds without it
- Flip Y only in the projection matrix; the viewport flipped it again and
  every model was drawn upside down
```
