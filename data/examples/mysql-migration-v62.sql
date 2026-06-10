-- PrismDB v62 MySQL migration fixture
CREATE DATABASE IF NOT EXISTS `app`;
USE `app`;
CREATE TABLE `users` (
  `id` BIGINT NOT NULL AUTO_INCREMENT,
  `email` VARCHAR(255) NOT NULL,
  `display_name` VARCHAR(120) DEFAULT NULL,
  `created_at` DATETIME DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`id`),
  UNIQUE KEY `uq_users_email` (`email`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
CREATE INDEX `idx_users_display_name` ON `users` (`display_name`);
INSERT INTO `users` (`email`, `display_name`) VALUES ('admin@example.local', 'Admin');
INSERT INTO `users` (`email`, `display_name`) VALUES ('reader@example.local', 'Reader');
SELECT * FROM `users` LIMIT 0,25;
