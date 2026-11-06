# 地图资料与存储方式

2026-11-06 的资料索引含249条记录，包括来源页、档案目录、公开图纸附件及外部地图引用；其中192份下载原件约159 MiB，另有两张从论文无损提取的CEPSR楼层图。索引记录数不等于独立地图数量。

## 文件位置

- `data/sources/manifest.json`：精简、可移植的资料索引，包含原始链接、版本、相对路径和校验值。
- `data/sources/catalog.html`：可在浏览器中搜索和筛选的资料目录。
- `data/raw/research_2026-11-06/`：本机完整资料归档，由Git忽略。
- `docs/proposal/CampusRoute_proposal.pdf`：项目proposal，随代码提交。

## 下载原件

原始图纸通过同一私有仓库的Release附件共享，不放入Git历史。接受仓库邀请并登录GitHub后，在仓库根目录执行：

```sh
mkdir -p .cache
gh release download resources-2026-11-06 --repo dogeheng/CampusRoute \
  --pattern campusroute-resources-2026-11-06.zip --dir .cache
python3 -m zipfile -e .cache/campusroute-resources-2026-11-06.zip .
python3 scripts/verify_resources.py
```

压缩包内有`data/raw/research_2026-11-06/`路径，可直接在项目根目录解压。附件包含下载原件、关键预览、原始索引和两张提取图；本地抓取页面证据不上传。附件的SHA-256记录在`data/sources/resource_bundle.json`。

## 版本与覆盖

- Pupin：Physics系公开1–14F两页导向图，校园层为5F，街道层为2F。
- CEPSR：公开7F实验室地图，以及2024博士论文中的历史4F、7F扫描。
- Mudd/Engineering Terrace：1960年200 Level历史平面和2026 Carleton局部图；完整现状逐层图仍缺。
- 无障碍地图包含楼间连接表，但旧地图不能证明通道今天开放、无门禁或无障碍。
- Lerner、Avery、NWC、宿舍及其他历史资料按索引中的版本和说明使用。

完整CAD和工程图的官方申请入口：
https://designconstruct.cufo.columbia.edu/content/campus-planning-and-space-information

## 为什么不把原件放进Git

本批原件尚未触及GitHub的单文件限制，但PDF和图片的历史版本会增加克隆和拉取成本。代码、schema、人工标注和轻量索引进入Git；大体积原件通过私有Release共享。后续更新原件时，创建新的资料包版本并更新校验值。

GitHub说明：https://docs.github.com/en/repositories/working-with-files/managing-large-files/about-large-files-on-github
